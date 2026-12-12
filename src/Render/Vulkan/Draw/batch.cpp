#include "Render/Vulkan/Draw/batch.hpp"

#include "Render/Vulkan/Mesh/mesh.hpp"
#include "Render/Vulkan/Mesh/store.hpp"
#include "Render/Vulkan/Material/store.hpp"
#include "Render/Vulkan/Mesh/pipeline.hpp"
#include "Render/Vulkan/buffer.hpp"
#include "Render/Vulkan/device.hpp"
#include "Render/Vulkan/Transfer/segment.hpp"
#include "Render/frame.hpp"

#ifdef NORTHREND_GPU_PROFILING
#include "Debug/interval.hpp"
#include "Debug/log.hpp"
#include "Debug/timing.hpp"

#include <chrono>
#endif

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <span>
#include <stdexcept>
#include <tuple>

namespace Northrend {

VulkanDrawBatch::VulkanDrawBatch(VulkanDevice& device) noexcept : device(device) {}

VulkanDrawBatch::~VulkanDrawBatch() = default;

void VulkanDrawBatch::allocate(const std::size_t count) {
	this->images.clear();
	this->images.resize(count);

	for (auto& image : this->images) {
		image.pendingTransforms = {0, this->transforms.size()};
	}
}

void VulkanDrawBatch::release() noexcept {
	this->images.clear();
	this->pages.clear();
	this->worldRanges.clear();
	this->transforms.clear();
	this->visibilityKey.reset();
	this->worldKey.reset();
	instanceResources = {};
	sectionResources = {};
	groupResources = {};
}

bool VulkanDrawBatch::update(const std::size_t imageIndex, const RenderFrame& frame, const VulkanMeshStore& meshes,
	const VulkanMaterialStore& materials, const std::span<const std::uint8_t> occlusionVisibility,
	const std::uint64_t occlusionRevision) {
	// Adding an unrelated material or mesh cannot invalidate a recorded draw. A reused
	// handle receives a newer revision even when it points into the same arena page.
	const auto dependencies = [&](Dependencies& cache, std::uint64_t revision, const auto&... lists) {
		const InstanceKey source {revision, meshes.revision(), materials.revision()};

		if (cache.source != source) {
			InstanceKey used {revision, 0, 0};
			const auto visit = [&](const auto& list) {
				for (const auto& draw : list) {
					used.meshes = std::max(used.meshes, meshes.revision(draw.mesh));
					used.materials = std::max(used.materials, materials.revision(draw.material));
				}
			};
			(visit(lists), ...);
			cache.source = source;
			cache.used = used;
		}

		return cache.used;
	};
	const auto instanceKey = dependencies(instanceResources, frame.instancesRevision, frame.instances);
	const auto sections = dependencies(sectionResources, frame.sectionsRevision, frame.sections);
	const auto priorGroups = groupResources.used;

	if (dependencies(groupResources, frame.groups.revision, frame.groups.opaque, frame.groups.blended) != priorGroups) {
		++groupVersion;
	}

	const VisibilityKey visible {instanceKey, frame.visibilityRevision, occlusionRevision};
	auto& image = this->images[imageIndex];
	const auto worldState = [&] {
		return WorldKey {
			frame.sectionsRevision,
			this->hasWorldInstances ? std::max(sections.meshes, instanceKey.meshes) : sections.meshes,
			this->hasWorldInstances ? std::max(sections.materials, instanceKey.materials) : sections.materials,
			this->hasWorldInstances ? std::optional(frame.instancesRevision) : std::nullopt,
			this->hasWorldInstances ? frame.visibilityRevision : 0
		};
	};

	if (image.groupVersion == groupVersion && this->visibilityKey == visible && this->worldKey == worldState() &&
		image.visibleVersion == this->visibleVersion && image.worldVersion == this->worldVersion) {
		return false;
	}

	this->pages.resize(meshes.page_count());

#ifdef NORTHREND_GPU_PROFILING
	static Timing rebuildTiming;
	const auto rebuildStart = std::chrono::steady_clock::now();
#endif

	const bool instancesChanged = !this->visibilityKey || this->visibilityKey->source != instanceKey;

	if (instancesChanged) {
		this->visibilityKey.reset();
		this->prepare_instances(frame, meshes, materials);
	}

	if (this->visibilityKey != visible) {
		this->visibilityKey.reset();
		TransformRange changed;

		for (auto& page : this->pages) {
			for (auto& batch : page) {
				build_instances(batch.instances, frame, occlusionVisibility, batch.visible, this->transforms, changed);
			}
		}

		for (auto& slot : this->images) {
			if (instancesChanged) {
				slot.pendingTransforms = {0, this->transforms.size()};
			} else if (!changed.empty()) {
				slot.pendingTransforms.include(changed.first, changed.end);
			}
		}

		this->visibilityKey = visible;
		++this->visibleVersion;
	}

	const WorldKey world = worldState();

	if (this->worldKey != world) {
		this->worldKey.reset();
		this->prepare_world(frame, meshes);
		this->worldKey = world;
		++this->worldVersion;
	}

	if (image.worldVersion != this->worldVersion && this->needsIndirect) {
		this->upload(image.indirectBuffer, std::as_bytes(std::span(this->worldRanges)),
			VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT);
	}

	if (!image.pendingTransforms.empty()) {
		const auto [first, end] = image.pendingTransforms;
		const auto matrices = std::span(this->transforms).subspan(first, end - first);
		this->upload(image.transformBuffer, std::as_bytes(matrices), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
			first * sizeof(Matrix4));
		image.pendingTransforms = {};
	}

	if (image.groupsRevision != frame.groups.revision) {
		this->upload(image.groupTransforms, std::as_bytes(std::span(frame.groups.transforms)),
			VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
		image.groupsRevision = frame.groups.revision;
	}

	image.groupVersion = groupVersion;
	image.visibleVersion = this->visibleVersion;
	image.worldVersion = this->worldVersion;

#ifdef NORTHREND_GPU_PROFILING
	const auto rebuildEnd = std::chrono::steady_clock::now();
	const double milliseconds = std::chrono::duration<double, std::milli>(rebuildEnd - rebuildStart).count();

	if (const auto summary = rebuildTiming.record(milliseconds)) {
		Timing::write("CPU draw batch rebuild", *summary);
	}
#endif

	return true;
}

VulkanDrawBatch::IndexBatch& VulkanDrawBatch::index_batch(const VulkanMesh& mesh) noexcept {
	return this->pages[mesh.page()][mesh.index_type() == VK_INDEX_TYPE_UINT16 ? 0 : 1];
}

void VulkanDrawBatch::prepare_instances(const RenderFrame& frame, const VulkanMeshStore& meshes,
	const VulkanMaterialStore& materials) {
	for (auto& page : this->pages) {
		for (auto& batch : page) {
			batch.instances.clear();
		}
	}

	this->hasWorldInstances = false;

	for (std::size_t index = 0; index < frame.instances.size(); ++index) {
		const RenderInstance& instance = frame.instances[index];
		const VulkanMesh* mesh = meshes.find(instance.mesh);

		if (!mesh) {
			continue;
		}

		if (instance.worldSpace) {
			this->hasWorldInstances = true;
			continue;
		}

		VulkanDraw draw = mesh->draw(instance.section, instance.level);
		draw.material = instance.material;
		const MaterialProperties properties = materials.properties(instance.material);
		this->index_batch(*mesh).instances.push_back(VulkanInstanceDraw {
			.draw = draw,
			.blendMode = properties.blendMode,
			.visibilityIndex = index,
			.doubleSided = (properties.flags & 0x4U) != 0
		});
	}

	this->transforms.clear();
	this->transforms.reserve(frame.instances.size());

	for (auto& page : this->pages) {
		for (auto& batch : page) {
			sort_instances(batch.instances);

			for (std::size_t first = 0; first < batch.instances.size();) {
				auto& head = batch.instances[first];
				std::size_t end = first + 1;

				// Adjacent identical draws can share one instanced draw in their existing order.
				while (end < batch.instances.size()) {
					const auto& next = batch.instances[end].draw;

					if (next.material != head.draw.material || next.vertexOffset != head.draw.vertexOffset ||
						next.firstIndex != head.draw.firstIndex || next.indexCount != head.draw.indexCount) {
						break;
					}

					++end;
				}

				if (end - first > std::numeric_limits<std::uint32_t>::max() - this->transforms.size()) {
					throw std::overflow_error("Vulkan draw batch exceeds the instance index range");
				}

				head.draw.firstInstance = static_cast<std::uint32_t>(this->transforms.size());
				head.draw.instanceCount = static_cast<std::uint32_t>(end - first);

				for (std::size_t i = first; i < end; ++i) {
					this->transforms.push_back(frame.instances[batch.instances[i].visibilityIndex].transform);
				}

				first = end;
			}
		}
	}
}

void VulkanDrawBatch::prepare_world(const RenderFrame& frame, const VulkanMeshStore& meshes) {
	for (auto& page : this->pages) {
		for (auto& batch : page) {
			batch.world.clear();
		}
	}

	if (this->hasWorldInstances) {
		for (std::size_t index = 0; index < frame.instances.size(); ++index) {
			const RenderInstance& instance = frame.instances[index];

			if (!instance.worldSpace ||
				(index < frame.instanceVisibility.size() && frame.instanceVisibility[index] == 0)) {
				continue;
			}

			const VulkanMesh* mesh = meshes.find(instance.mesh);

			if (!mesh) {
				continue;
			}

			VulkanDraw draw = mesh->draw(instance.section, instance.level);
			draw.detailLevel = instance.level;
			draw.material = instance.material;
			this->index_batch(*mesh).world.push_back(draw);
		}
	}

	for (const RenderSections& sections : frame.sections) {
		const VulkanMesh* mesh = meshes.find(sections.mesh);

		if (!mesh) {
			continue;
		}

		auto& draws = this->index_batch(*mesh).world;

		for (std::size_t section = 0; section < RenderSections::Count; ++section) {
			if ((sections.visibility & (std::uint16_t {1} << section)) == 0) {
				continue;
			}

			VulkanDraw draw = mesh->draw(section, sections.levels[section]);
			draw.material = sections.material;
			draw.shading = sections.shading[section];
			draws.push_back(draw);
		}
	}

	this->worldRanges.clear();
	this->needsIndirect = false;
#ifdef NORTHREND_GPU_PROFILING
	this->worldDrawCalls = 0;
	this->worldTriangles = 0;
#endif

	for (auto& page : this->pages) {
		for (auto& batch : page) {
			batch.groups.clear();
			build_groups(batch.world, batch.groups, this->worldRanges);

			for (const auto& group : batch.groups) {
				const bool indirect = this->device.multi_draw_indirect() && group.commandCount > DirectRangeLimit;
				this->needsIndirect |= indirect;
#ifdef NORTHREND_GPU_PROFILING
				this->worldDrawCalls += indirect ? 1 : group.commandCount;
#endif
			}
		}
	}

#ifdef NORTHREND_GPU_PROFILING
	for (const auto& command : this->worldRanges) {
		this->worldTriangles += static_cast<std::uint64_t>(command.indexCount) * command.instanceCount / 3;
	}
#endif
}

void VulkanDrawBatch::upload(std::unique_ptr<VulkanBuffer>& buffer, std::span<const std::byte> bytes,
	VkBufferUsageFlags usage, VkDeviceSize offset) {
	if (bytes.empty()) {
		return;
	}

	const auto required = offset + bytes.size();

	if (!buffer || buffer->size() < required) {
		const VkDeviceSize size = capacity(buffer ? buffer->size() : 0, required);
		buffer = std::make_unique<VulkanBuffer>(this->device, size, VK_BUFFER_USAGE_TRANSFER_DST_BIT | usage,
			VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, true);
	}

	// The acquired image's fence has completed, and queue submission makes coherent host writes visible.
	if (void* mapped = buffer->mapped_data()) {
		std::memcpy(static_cast<std::byte*>(mapped) + offset, bytes.data(), bytes.size());
		return;
	}

	const VulkanTransferSegment segment {.data = bytes, .offset = 0};
	this->device.upload_buffer(buffer->handle(), offset, bytes.size(), std::span(&segment, 1));
}

void VulkanDrawBatch::draw_world(const VkCommandBuffer commandBuffer, const std::size_t imageIndex,
	const VulkanMeshStore& meshes, const VulkanMaterialStore& materials,
	const VulkanMeshPipeline& pipeline) const noexcept {
	if (this->worldRanges.empty()) {
		return;
	}

	const ImageBuffers& source = this->images[imageIndex];

#ifdef NORTHREND_GPU_PROFILING
	static Interval drawInterval;

	if (drawInterval.elapsed()) {
		Log::info("Draw: calls=", this->worldDrawCalls, " commands=", this->worldRanges.size(),
			" triangles=", this->worldTriangles);
	}
#endif

	std::optional<TerrainShading> shading;
	MaterialHandle boundMaterial;
	constexpr VkDeviceSize offset = 0;

	for (std::size_t page = 0; page < meshes.page_count(); ++page) {
		const auto& unsigned16 = this->pages[page][0].groups;
		const auto& unsigned32 = this->pages[page][1].groups;

		if (unsigned16.empty() && unsigned32.empty()) {
			continue;
		}

		const VkBuffer meshBuffer = meshes.buffer(page);
		vkCmdBindVertexBuffers(commandBuffer, 0, 1, &meshBuffer, &offset);

		if (!unsigned16.empty()) {
			vkCmdBindIndexBuffer(commandBuffer, meshBuffer, 0, VK_INDEX_TYPE_UINT16);
			this->draw_world_groups(commandBuffer, unsigned16, source, materials, pipeline, boundMaterial, shading);
		}

		if (!unsigned32.empty()) {
			vkCmdBindIndexBuffer(commandBuffer, meshBuffer, 0, VK_INDEX_TYPE_UINT32);
			this->draw_world_groups(commandBuffer, unsigned32, source, materials, pipeline, boundMaterial, shading);
		}
	}
}

void VulkanDrawBatch::draw_wmo(const VkCommandBuffer commandBuffer, const std::size_t imageIndex,
	const VulkanMeshStore& meshes, const VulkanMaterialStore& materials, VulkanMeshPipeline& pipeline) const noexcept {
#ifdef NORTHREND_GPU_PROFILING
	static Interval transformedInterval;

	if (transformedInterval.elapsed()) {
		std::uint64_t calls = 0;
		std::uint64_t triangles = 0;
		std::uint64_t materialSwitches = 0;
		std::uint64_t pipelineSwitches = 0;
		std::uint64_t cullingSwitches = 0;
		MaterialHandle activeMaterial;
		std::uint32_t activePipeline = std::numeric_limits<std::uint32_t>::max();
		bool activeDoubleSided = false;

		for (const auto& page : this->pages) {
			for (const auto& batch : page) {
				for (const VulkanDraw& draw : batch.visible) {
					triangles += static_cast<std::uint64_t>(draw.indexCount) * draw.instanceCount / 3;

					++calls;

					if (draw.material != activeMaterial) {
						activeMaterial = draw.material;
						++materialSwitches;
					}

					const MaterialProperties properties = materials.properties(draw.material);
					const bool doubleSided = (properties.flags & 0x4U) != 0;
					const std::uint32_t pipeline = properties.blendMode;

					if (pipeline != activePipeline) {
						activePipeline = pipeline;
						++pipelineSwitches;
					}

					if (doubleSided != activeDoubleSided) {
						activeDoubleSided = doubleSided;
						++cullingSwitches;
					}
				}
			}
		}

		Log::info("WMO draw: calls=", calls, " triangles=", triangles, " materials=", materialSwitches,
			" pipelines=", pipelineSwitches, " culling=", cullingSwitches);
	}
#endif

	const auto& source = this->images[imageIndex];
	constexpr VkDeviceSize offsets[] {0, 0};
	TransformedState state;

	for (std::size_t page = 0; page < meshes.page_count(); ++page) {
		const auto& unsigned16 = this->pages[page][0].visible;
		const auto& unsigned32 = this->pages[page][1].visible;

		if (unsigned16.empty() && unsigned32.empty()) {
			continue;
		}

		const VkBuffer vertexBuffers[] {meshes.buffer(page), source.transformBuffer->handle()};
		vkCmdBindVertexBuffers(commandBuffer, 0, 2, vertexBuffers, offsets);

		if (!unsigned16.empty()) {
			vkCmdBindIndexBuffer(commandBuffer, vertexBuffers[0], 0, VK_INDEX_TYPE_UINT16);

			draw_transformed_group(commandBuffer, unsigned16, materials, pipeline, state);
		}

		if (!unsigned32.empty()) {
			vkCmdBindIndexBuffer(commandBuffer, vertexBuffers[0], 0, VK_INDEX_TYPE_UINT32);
			draw_transformed_group(commandBuffer, unsigned32, materials, pipeline, state);
		}
	}
}

void VulkanDrawBatch::draw_doodads(const VkCommandBuffer commandBuffer, const std::size_t imageIndex,
	const VulkanMeshStore& meshes, const VulkanMaterialStore& materials, VulkanMeshPipeline& pipeline,
	const std::span<const InstancedSection> sections) const noexcept {
	const auto& source = this->images[imageIndex];
	constexpr VkDeviceSize offsets[] {0, 0};
	TransformedState state;
	std::size_t lastPage = std::numeric_limits<std::size_t>::max();
	VkIndexType lastIndexType = VK_INDEX_TYPE_MAX_ENUM;

	for (const auto& section : sections) {
		const auto* mesh = meshes.find(section.mesh);

		if (!mesh) {
			continue;
		}

		if (mesh->page() != lastPage) {
			const VkBuffer buffers[] {meshes.buffer(mesh->page()), source.groupTransforms->handle()};
			vkCmdBindVertexBuffers(commandBuffer, 0, 2, buffers, offsets);
		}

		if (mesh->page() != lastPage || mesh->index_type() != lastIndexType) {
			lastPage = mesh->page();
			lastIndexType = mesh->index_type();
			vkCmdBindIndexBuffer(commandBuffer, meshes.buffer(lastPage), 0, lastIndexType);
		}

		auto draw = mesh->draw(section.section, section.level);
		draw.firstInstance = section.first;
		draw.instanceCount = section.count;
		draw.material = section.material;
		draw_transformed_group(commandBuffer, std::span(&draw, 1), materials, pipeline, state);
	}
}

#ifdef NORTHREND_GPU_PROFILING
void VulkanDrawBatch::log_doodads(const VulkanMeshStore& meshes, const RenderInstanceGroups& groups) {
	static Interval interval;

	if (interval.elapsed()) {
		std::uint64_t doodadTriangles = 0;
		std::array<std::array<std::uint64_t, 4>, 3> lodTriangles {};

		for (const auto& sections : {std::span(groups.opaque), std::span(groups.blended)}) {
			for (const auto& section : sections) {
				if (const auto* mesh = meshes.find(section.mesh)) {
					const auto count = static_cast<std::uint64_t>(
										   mesh->draw(section.section, section.level).indexCount) *
						section.count / 3;
					doodadTriangles += count;

					if (section.level < lodTriangles.front().size()) {
						lodTriangles[sections.data() == groups.blended.data() ?
								2 :
								std::min<unsigned>(1, section.pipelineKey / 2)][section.level] += count;
					}
				}
			}
		}

		constexpr std::array names {"opaque", "alpha_test", "blended"};

		for (std::size_t i = 0; i < names.size(); ++i) {
			Log::info("M2 triangles ", names[i], ": lod0=", lodTriangles[i][0], " lod1=", lodTriangles[i][1],
				" lod2=", lodTriangles[i][2], " lod3=", lodTriangles[i][3]);
		}

		Log::info("M2 draw: calls=", groups.opaque.size() + groups.blended.size(), " blended=", groups.blended.size(),
			" transforms=", groups.transforms.size(), " triangles=", doodadTriangles);
	}
}
#endif

VkDeviceSize VulkanDrawBatch::capacity(const VkDeviceSize current, const VkDeviceSize required) {
	VkDeviceSize result = current == 0 ? InitialCapacity : current;

	while (result < required) {
		if (result > std::numeric_limits<VkDeviceSize>::max() / 2) {
			return required;
		}

		result *= 2;
	}

	return result;
}

void VulkanDrawBatch::build_groups(std::vector<VulkanDraw>& draws, std::vector<WorldGroup>& groups,
	std::vector<VkDrawIndexedIndirectCommand>& commands) {
	std::ranges::sort(draws, {}, [](const VulkanDraw& draw) {
		return std::tie(draw.shading, draw.detailLevel, draw.material, draw.vertexOffset, draw.firstIndex);
	});

	for (const VulkanDraw& draw : draws) {
		if (draw.indexCount == 0) {
			continue;
		}

		if (commands.size() >= std::numeric_limits<std::uint32_t>::max()) {
			throw std::overflow_error("Vulkan indirect draw count exceeds the supported range");
		}

		if (groups.empty() || groups.back().material != draw.material || groups.back().shading != draw.shading) {
			groups.push_back(WorldGroup {
				.material = draw.material,
				.firstCommand = static_cast<std::uint32_t>(commands.size()),
				.commandCount = 0,
				.shading = draw.shading
			});
		} else {
			auto& previous = commands.back();

			if (draw.vertexOffset == previous.vertexOffset && draw.firstInstance == previous.firstInstance &&
				draw.instanceCount == 1 && previous.instanceCount == 1 && previous.indexCount % 3 == 0 &&
				static_cast<std::uint64_t>(previous.firstIndex) + previous.indexCount == draw.firstIndex &&
				draw.indexCount <= std::numeric_limits<std::uint32_t>::max() - previous.indexCount) {
				previous.indexCount += draw.indexCount;
				continue;
			}
		}

		commands.push_back(VkDrawIndexedIndirectCommand {
			.indexCount = draw.indexCount,
			.instanceCount = draw.instanceCount,
			.firstIndex = draw.firstIndex,
			.vertexOffset = draw.vertexOffset,
			.firstInstance = draw.firstInstance
		});
		++groups.back().commandCount;
	}
}

void VulkanDrawBatch::sort_instances(std::vector<VulkanInstanceDraw>& instances) {
	const auto key = [](const VulkanInstanceDraw& instance) {
		const auto& draw = instance.draw;
		return std::tie(instance.blendMode, instance.doubleSided, draw.material, draw.vertexOffset, draw.firstIndex,
			draw.indexCount);
	};
	std::stable_sort(instances.begin(), instances.end(), [&](const auto& left, const auto& right) {
		// Blended instances retain their original order after the opaque draws.
		if (left.blendMode >= 2 || right.blendMode >= 2) {
			return left.blendMode < 2;
		}

		return key(left) < key(right);
	});
}

void VulkanDrawBatch::TransformRange::include(std::size_t begin, std::size_t limit) noexcept {
	this->first = std::min(this->first, begin);
	this->end = std::max(this->end, limit);
}

void VulkanDrawBatch::build_instances(const std::vector<VulkanInstanceDraw>& instances, const RenderFrame& frame,
	const std::span<const std::uint8_t> occlusionVisibility, std::vector<VulkanDraw>& draws,
	std::vector<Matrix4>& transforms, TransformRange& changed) {
	draws.clear();

	for (std::size_t first = 0; first < instances.size();) {
		const auto& head = instances[first];
		const auto end = first + head.draw.instanceCount;
		VulkanDraw draw = head.draw;
		draw.instanceCount = 0;

		for (std::size_t i = first; i < end; ++i) {
			const auto index = instances[i].visibilityIndex;

			if ((index < frame.instanceVisibility.size() && frame.instanceVisibility[index] == 0) ||
				(index < occlusionVisibility.size() && occlusionVisibility[index] == 0)) {
				continue;
			}

			if (head.draw.instanceCount > 1) {
				const auto slot = draw.firstInstance + draw.instanceCount;
				const auto& transform = frame.instances[index].transform;

				if (std::memcmp(&transforms[slot], &transform, sizeof(Matrix4)) != 0) {
					transforms[slot] = transform;
					changed.include(slot, static_cast<std::size_t>(slot) + 1);
				}
			}

			++draw.instanceCount;
		}

		first = end;

		if (draw.instanceCount == 0) {
			continue;
		}

		// Two adjacent opaque ranges with the same placement produce the same ordered triangle list as one draw.
		if (head.blendMode < 2 && draw.instanceCount == 1 && !draws.empty()) {
			auto& previous = draws.back();

			if (previous.instanceCount == 1 && previous.material == draw.material &&
				previous.vertexOffset == draw.vertexOffset && previous.indexCount % 3 == 0 &&
				static_cast<std::uint64_t>(previous.firstIndex) + previous.indexCount == draw.firstIndex &&
				draw.indexCount <= std::numeric_limits<std::uint32_t>::max() - previous.indexCount &&
				std::memcmp(&transforms[previous.firstInstance], &transforms[draw.firstInstance], sizeof(Matrix4)) ==
					0) {
				previous.indexCount += draw.indexCount;
				continue;
			}
		}

		draws.push_back(draw);
	}
}

void VulkanDrawBatch::draw_world_groups(const VkCommandBuffer commandBuffer, const std::vector<WorldGroup>& groups,
	const ImageBuffers& source, const VulkanMaterialStore& materials, const VulkanMeshPipeline& pipeline,
	MaterialHandle& boundMaterial, std::optional<TerrainShading>& shading) const noexcept {
	const VkPipelineLayout pipelineLayout = pipeline.pipeline_layout();
	static constexpr std::uint32_t CommandStride = sizeof(VkDrawIndexedIndirectCommand);

	for (const WorldGroup& group : groups) {
		if (shading != group.shading) {
			pipeline.bind_world(commandBuffer, group.shading);
			shading = group.shading;
		}

		if (boundMaterial != group.material) {
			materials.bind(commandBuffer, pipelineLayout, group.material);
			boundMaterial = group.material;
		}

		if (this->device.multi_draw_indirect() && group.commandCount > DirectRangeLimit) {
			const VkDeviceSize offset = static_cast<VkDeviceSize>(group.firstCommand) * CommandStride;
			vkCmdDrawIndexedIndirect(commandBuffer, source.indirectBuffer->handle(), offset, group.commandCount,
				CommandStride);
			continue;
		}

		for (std::uint32_t command = 0; command < group.commandCount; ++command) {
			const auto& draw = this->worldRanges[group.firstCommand + command];
			vkCmdDrawIndexed(commandBuffer, draw.indexCount, draw.instanceCount, draw.firstIndex, draw.vertexOffset,
				draw.firstInstance);
		}
	}
}

void VulkanDrawBatch::draw_transformed_group(const VkCommandBuffer commandBuffer,
	const std::span<const VulkanDraw> draws, const VulkanMaterialStore& materials, VulkanMeshPipeline& pipeline,
	TransformedState& state) noexcept {
	const VkPipelineLayout pipelineLayout = pipeline.pipeline_layout();

	for (const VulkanDraw& draw : draws) {
		if (draw.material != state.material || !state.properties) {
			const auto properties = materials.properties(draw.material);

			if (state.properties != properties) {
				const bool doubleSided = (properties.flags & 0x4U) != 0;
				const bool impostor = properties.shader == MaterialProperties::Impostor;

				if (!state.properties || state.properties->blendMode != properties.blendMode ||
					(state.properties->shader == MaterialProperties::Impostor) != impostor) {
					pipeline.bind_transformed(commandBuffer, properties.blendMode, doubleSided, impostor);
				} else if (((state.properties->flags ^ properties.flags) & 0x4U) != 0) {
					if (pipeline.dynamic_culling()) {
						pipeline.set_double_sided(commandBuffer, doubleSided);
					} else {
						pipeline.bind_transformed(commandBuffer, properties.blendMode, doubleSided, impostor);
					}
				}

				vkCmdPushConstants(commandBuffer, pipelineLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(properties),
					&properties);
				state.properties = properties;
			}

			materials.bind(commandBuffer, pipelineLayout, draw.material);
			state.material = draw.material;
		}

		vkCmdDrawIndexed(commandBuffer, draw.indexCount, draw.instanceCount, draw.firstIndex, draw.vertexOffset,
			draw.firstInstance);
	}
}
}
