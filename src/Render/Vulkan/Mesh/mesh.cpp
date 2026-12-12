#include "Render/Vulkan/Mesh/mesh.hpp"

#include "Render/Vulkan/Mesh/arena.hpp"
#include "Render/Mesh/vertex.hpp"

#include <limits>
#include <stdexcept>

namespace Northrend {

VulkanMesh::VulkanMesh(VulkanMeshArena& arena, const MeshData& data) :
	arena(arena), allocation(), levelsPerSection(data.level_count()), indexType(vulkan_index_type(data.index_type())) {
	const std::span<const std::byte> vertices = data.vertices();
	const std::span<const MeshLevel> sourceLevels = data.levels();
	const std::size_t indexSize = this->indexType == VK_INDEX_TYPE_UINT16 ? sizeof(std::uint16_t) :
																			sizeof(std::uint32_t);
	const std::size_t remainder = vertices.size_bytes() % indexSize;
	const std::size_t padding = remainder == 0 ? 0 : indexSize - remainder;
	VkDeviceSize offset = 0;
	this->levels.resize(sourceLevels.size());
	std::vector<VulkanTransferSegment> segments;
	segments.reserve(sourceLevels.size() + 1);

	// The full-resolution sections stay contiguous so adjacent draws can be merged.
	VkDeviceSize baseSize = 0;
	std::size_t baseSegments = 0;

	for (std::size_t lod = 0; lod < this->levelsPerSection; ++lod) {
		for (std::size_t index = lod; index < sourceLevels.size(); index += this->levelsPerSection) {
			const auto& level = sourceLevels[index];
			auto& result = this->levels[index];
			result = {.indexOffset = offset, .indexCount = level.indexCount, .firstVertex = level.firstVertex};

			if (level.indices.empty()) {
				continue;
			}

			// Preserved material sections often reference their original indices at every LOD.
			for (auto prior = index - lod; prior < index; ++prior) {
				if (sourceLevels[prior].indices.data() == level.indices.data() &&
					sourceLevels[prior].indices.size() == level.indices.size()) {
					result.indexOffset = this->levels[prior].indexOffset;
					break;
				}
			}

			if (result.indexOffset != offset) {
				continue;
			}

			if (level.indices.size_bytes() > std::numeric_limits<VkDeviceSize>::max() - offset) {
				throw std::overflow_error("Vulkan mesh size overflow");
			}

			segments.push_back({.data = level.indices, .offset = offset});
			offset += level.indices.size_bytes();
		}

		if (lod == 0) {
			baseSize = offset;
			baseSegments = segments.size();
		}
	}

	const auto vertexSize = vertices.size_bytes() + padding;

	if (offset > std::numeric_limits<VkDeviceSize>::max() - vertexSize) {
		throw std::overflow_error("Vulkan mesh size overflow");
	}

	VkDeviceSize sharedSize = 0, sharedOffset = 0;
	auto privateSegments = std::span(segments);

	if (data.reusable_indices()) {
		const auto shared = this->arena.allocate_with_shared_indices(vertexSize + (offset - baseSize), baseSize,
			privateSegments.first(baseSegments));

		if (shared) {
			this->allocation = shared->vertices;
			sharedSize = baseSize;
			sharedOffset = shared->indexOffset;
			privateSegments = privateSegments.subspan(baseSegments);
		}
	}

	const auto privateSize = vertexSize + (offset - sharedSize);

	if (!sharedSize) {
		this->allocation = this->arena.allocate(privateSize);
	}

	for (auto& level : this->levels) {
		level.indexOffset = level.indexOffset < sharedSize ?
			sharedOffset + level.indexOffset :
			this->allocation.offset + vertexSize + (level.indexOffset - sharedSize);
	}

	for (auto& segment : privateSegments) {
		segment.offset = vertexSize + (segment.offset - sharedSize);
	}

	try {
		// Copy the vertex segment into the reserved trailing slot. Skip any shared prefix during upload.
		segments.push_back({.data = vertices, .offset = 0});
		this->arena.upload(this->allocation, privateSize, std::span(segments).subspan(sharedSize ? baseSegments : 0));
	} catch (...) {
		this->arena.release(this->allocation);
		throw;
	}
}

VulkanMesh::~VulkanMesh() {
	this->arena.release(this->allocation);
}

VkIndexType VulkanMesh::vulkan_index_type(const MeshIndexType type) noexcept {
	return type == MeshIndexType::unsigned16 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32;
}

VulkanDraw VulkanMesh::draw(const std::size_t section, const std::size_t level) const {
	if (section >= this->levels.size() / this->levelsPerSection || level >= this->levelsPerSection) {
		throw std::out_of_range("Vulkan mesh section or level is outside the mesh");
	}

	const Level& selected = this->levels[section * this->levelsPerSection + level];
	const VkDeviceSize indexSize = this->indexType == VK_INDEX_TYPE_UINT16 ? sizeof(std::uint16_t) :
																			 sizeof(std::uint32_t);
	const VkDeviceSize absoluteIndexOffset = selected.indexOffset;
	const VkDeviceSize firstIndex = absoluteIndexOffset / indexSize;

	if (this->allocation.offset % sizeof(MeshVertex) != 0) {
		throw std::runtime_error("Vulkan mesh allocation is not aligned to its vertex layout");
	}

	const VkDeviceSize vertexOffset = this->allocation.offset / sizeof(MeshVertex) + selected.firstVertex;

	if (firstIndex > std::numeric_limits<std::uint32_t>::max() ||
		vertexOffset > static_cast<VkDeviceSize>(std::numeric_limits<std::int32_t>::max())) {
		throw std::overflow_error("Vulkan mesh arena offset exceeds indexed drawing limits");
	}

	return VulkanDraw {
		.indexCount = selected.indexCount,
		.firstIndex = static_cast<std::uint32_t>(firstIndex),
		.vertexOffset = static_cast<std::int32_t>(vertexOffset),
		.firstInstance = 0,
		.instanceCount = 1,
		.detailLevel = 0,
		.material = {}
	};
}

VkIndexType VulkanMesh::index_type() const noexcept {
	return this->indexType;
}

std::size_t VulkanMesh::page() const noexcept {
	return this->allocation.page;
}

}
