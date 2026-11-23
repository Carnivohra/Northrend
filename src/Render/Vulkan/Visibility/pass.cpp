#include "Render/Vulkan/Visibility/pass.hpp"

#include "Render/Vulkan/Shader/module.hpp"
#include "Render/Vulkan/Depth/pyramid.hpp"
#include "Render/Vulkan/Shader/Visibility/cluster.hpp"
#include "Render/Vulkan/buffer.hpp"
#include "Render/Vulkan/device.hpp"
#include "Render/frame.hpp"

#ifdef NORTHREND_GPU_PROFILING
#include "Debug/interval.hpp"
#include "Debug/log.hpp"
#endif

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>

namespace Northrend {

VulkanVisibilityPass::VulkanVisibilityPass(VulkanDevice& device, const VulkanDepthPyramid& depthPyramid,
	const std::size_t imageCount) : device(device), depthPyramid(depthPyramid) {
	try {
		this->create_layout();
		this->create_sampler();
		this->create_slots(depthPyramid, imageCount);
		this->pipeline = create_compute_pipeline(this->device.handle(), this->pipelineLayout,
			VulkanShader::ClusterVisibility);
	} catch (...) {
		this->destroy();
		throw;
	}
}

VulkanVisibilityPass::~VulkanVisibilityPass() {
	this->destroy();
}

void VulkanVisibilityPass::collect(const std::size_t imageIndex, const RenderFrame& frame) {
	Slot& slot = this->slots[imageIndex];

	if (!slot.pending || slot.submissionSerial <= this->lastCollectedSerial) {
		if (this->instanceVisibility.size() != frame.instances.size() ||
			(this->hasOcclusionHistory &&
				(this->membershipRevision != frame.clustersRevision ||
					this->occlusionInstanceRevision != frame.instancesRevision ||
					!camera_compatible(this->occlusionCamera, frame.camera)))) {
			this->reset_visibility(frame.instances.size(), frame.clustersRevision);
		}

		return;
	}

	slot.pending = false;
	this->lastCollectedSerial = slot.submissionSerial;

	if (slot.clusterRevision != frame.clustersRevision || slot.instanceRevision != frame.instancesRevision ||
		slot.clusterCount != frame.clusters.size() || !camera_compatible(slot.camera, frame.camera)) {
		this->reset_visibility(frame.instances.size(), frame.clustersRevision);
		return;
	}

	const std::span<const std::uint32_t> results(slot.mappedVisibility, slot.clusterCount);

	if (std::ranges::find(results, 0U) == results.end()) {
		if (this->hasOcclusionHistory || this->instanceVisibility.size() != frame.instances.size()) {
			this->reset_visibility(frame.instances.size(), frame.clustersRevision);
		}

		this->nextProbe = std::chrono::steady_clock::now() + ProbeInterval;
	} else {
		this->nextProbe = {};
		this->apply_occlusion(slot, frame);
	}

#ifdef NORTHREND_GPU_PROFILING
	static Interval visibilityInterval;

	if (visibilityInterval.elapsed()) {
		const auto occluded = std::ranges::count(results, 0U);
		const auto visibleInstances = std::ranges::count(this->instanceVisibility, std::uint8_t {1});
		Log::info("GPU visibility: clusters=", results.size(), " visible_clusters=", results.size() - occluded,
			" near_plane=", std::ranges::count(results, 2U), " outside=", std::ranges::count(results, 3U),
			" hzb=", std::ranges::count(results, 1U), " occluded=", occluded, " instances=", frame.instances.size(),
			" visible_instances=", visibleInstances);
	}
#endif
}

void VulkanVisibilityPass::apply_occlusion(const Slot& slot, const RenderFrame& frame) {
	if (this->hasOcclusionHistory &&
		(this->occlusionInstanceRevision != slot.instanceRevision ||
			camera_compatible(this->occlusionCamera, slot.camera))) {
		this->occlusionHistory.clear();
	}

	if (this->membershipRevision != frame.clustersRevision || this->membershipCounts.size() != frame.instances.size()) {
		this->membershipCounts.assign(frame.instances.size(), 0);
		this->occlusionHistory.assign(frame.clusters.size(), 0);

		for (const std::uint32_t reference : frame.clusterReferences) {
			if (reference < this->membershipCounts.size() &&
				this->membershipCounts[reference] != std::numeric_limits<std::uint16_t>::max()) {
				++this->membershipCounts[reference];
			}
		}

		this->membershipRevision = frame.clustersRevision;
	}

	if (this->occlusionHistory.size() != frame.clusters.size()) {
		this->occlusionHistory.assign(frame.clusters.size(), 0);
	}

	this->pendingVisibility.assign(frame.instances.size(), 1);
	this->occludedMemberships.assign(frame.instances.size(), 0);

	for (std::size_t clusterIndex = 0; clusterIndex < frame.clusters.size(); ++clusterIndex) {
		const bool visible = slot.mappedVisibility[clusterIndex] != 0;
		std::uint8_t& history = this->occlusionHistory[clusterIndex];
		history = visible ? 0 : static_cast<std::uint8_t>(std::min<std::uint32_t>(history + 1, 2));

		if (history < 2) {
			continue;
		}

		const RenderClusterInstance& cluster = frame.clusters[clusterIndex];
		const std::size_t end = static_cast<std::size_t>(cluster.firstReference) + cluster.referenceCount;

		for (std::size_t referenceIndex = cluster.firstReference;
			referenceIndex < end && referenceIndex < frame.clusterReferences.size(); ++referenceIndex) {
			const std::uint32_t instance = frame.clusterReferences[referenceIndex];

			if (instance < this->occludedMemberships.size() &&
				this->occludedMemberships[instance] != std::numeric_limits<std::uint16_t>::max()) {
				++this->occludedMemberships[instance];
			}
		}
	}

	for (std::size_t instance = 0; instance < this->pendingVisibility.size(); ++instance) {
		if (this->membershipCounts[instance] != 0 &&
			this->occludedMemberships[instance] == this->membershipCounts[instance]) {
			this->pendingVisibility[instance] = 0;
		}
	}

	this->hasOcclusionHistory = true;
	this->occlusionCamera = slot.camera;
	this->occlusionInstanceRevision = slot.instanceRevision;

	if (this->pendingVisibility != this->instanceVisibility) {
		this->instanceVisibility.swap(this->pendingVisibility);
		++this->visibilityRevision;
	}
}

void VulkanVisibilityPass::prepare(const std::size_t imageIndex, const RenderFrame& frame,
	const Matrix4& viewProjection) {
	Slot& slot = this->slots[imageIndex];
	slot.clusterCount = 0;

	if (frame.clusters.empty() || std::chrono::steady_clock::now() < this->nextProbe) {
		return;
	}

	this->resize_slot(slot, frame.clusters.size());
	const bool uploadBounds = slot.boundsRevision != frame.clustersRevision;
	slot.clusterCount = static_cast<std::uint32_t>(frame.clusters.size());
	slot.clusterRevision = frame.clustersRevision;
	slot.instanceRevision = frame.instancesRevision;
	slot.camera = frame.camera;
	*slot.mappedSettings = Settings {
		.viewProjection = viewProjection,
		.width = this->depthPyramid.extent().width,
		.height = this->depthPyramid.extent().height,
		.mipCount = this->depthPyramid.mip_count(),
		.clusterCount = slot.clusterCount
	};

	if (uploadBounds) {
		for (std::size_t index = 0; index < frame.clusters.size(); ++index) {
			const RenderClusterInstance& source = frame.clusters[index];
			slot.mappedBounds[index] = Bounds {
				.minimum = {source.minimum.x, source.minimum.y, source.minimum.z, 0.0F},
				.maximum = {source.maximum.x, source.maximum.y, source.maximum.z, 0.0F}
			};
		}

		slot.boundsRevision = frame.clustersRevision;
	}
}

bool VulkanVisibilityPass::dispatches(const std::size_t imageIndex) const noexcept {
	return this->slots[imageIndex].clusterCount != 0;
}

void VulkanVisibilityPass::record(const VkCommandBuffer commandBuffer, const std::size_t imageIndex) const noexcept {
	const Slot& slot = this->slots[imageIndex];

	if (slot.clusterCount == 0) {
		return;
	}

	const std::array<VkBufferMemoryBarrier, 3> inputBarriers {
		VkBufferMemoryBarrier {
			.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
			.pNext = nullptr,
			.srcAccessMask = VK_ACCESS_HOST_WRITE_BIT,
			.dstAccessMask = VK_ACCESS_UNIFORM_READ_BIT,
			.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
			.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
			.buffer = slot.settings->handle(),
			.offset = 0,
			.size = sizeof(Settings)
		},
		VkBufferMemoryBarrier {
			.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
			.pNext = nullptr,
			.srcAccessMask = VK_ACCESS_HOST_WRITE_BIT,
			.dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
			.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
			.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
			.buffer = slot.bounds->handle(),
			.offset = 0,
			.size = slot.clusterCount * sizeof(Bounds)
		},
		VkBufferMemoryBarrier {
			.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
			.pNext = nullptr,
			.srcAccessMask = VK_ACCESS_HOST_READ_BIT,
			.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
			.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
			.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
			.buffer = slot.visibility->handle(),
			.offset = 0,
			.size = slot.clusterCount * sizeof(std::uint32_t)
		}
	};
	vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr,
		static_cast<std::uint32_t>(inputBarriers.size()), inputBarriers.data(), 0, nullptr);
	vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, this->pipeline);
	vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, this->pipelineLayout, 0, 1, &slot.descriptor,
		0, nullptr);
	vkCmdDispatch(commandBuffer, (slot.clusterCount + 63) / 64, 1, 1);

	const VkBufferMemoryBarrier outputBarrier {
		.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
		.pNext = nullptr,
		.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
		.dstAccessMask = VK_ACCESS_HOST_READ_BIT,
		.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
		.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
		.buffer = slot.visibility->handle(),
		.offset = 0,
		.size = slot.clusterCount * sizeof(std::uint32_t)
	};
	vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, nullptr,
		1, &outputBarrier, 0, nullptr);
}

void VulkanVisibilityPass::submitted(const std::size_t imageIndex, const std::uint64_t serial) noexcept {
	Slot& slot = this->slots[imageIndex];
	slot.submissionSerial = serial;
#if defined(NORTHREND_BENCHMARK_DISABLE_HZB) || defined(NORTHREND_BENCHMARK_DISABLE_OCCLUSION)
	slot.pending = false;
#else
	slot.pending = slot.clusterCount != 0;

	if (slot.pending && this->nextProbe != std::chrono::steady_clock::time_point {}) {
		this->nextProbe = std::chrono::steady_clock::now() + ProbeInterval;
	}
#endif
}

std::span<const std::uint8_t> VulkanVisibilityPass::instance_visibility() const noexcept {
	return this->instanceVisibility;
}

std::uint64_t VulkanVisibilityPass::visibility_revision() const noexcept {
	return this->visibilityRevision;
}

std::size_t VulkanVisibilityPass::buffer_capacity(const std::size_t required) noexcept {
	return std::bit_ceil(std::max(required, std::size_t {64}));
}

bool VulkanVisibilityPass::camera_compatible(const Camera& submitted, const Camera& current) noexcept {
	const float x = submitted.position.x - current.position.x;
	const float y = submitted.position.y - current.position.y;
	const float z = submitted.position.z - current.position.z;
	const float distanceSquared = x * x + y * y + z * z;
	const float orientationDot = std::abs(submitted.orientation.x * current.orientation.x +
		submitted.orientation.y * current.orientation.y + submitted.orientation.z * current.orientation.z +
		submitted.orientation.w * current.orientation.w);
	return distanceSquared <= 4.0F && orientationDot >= 0.99999F &&
		submitted.verticalFieldOfView == current.verticalFieldOfView && submitted.nearPlane == current.nearPlane &&
		submitted.farPlane == current.farPlane;
}

void VulkanVisibilityPass::create_layout() {
	const std::array<VkDescriptorSetLayoutBinding, 4> bindings {
		VkDescriptorSetLayoutBinding {
			.binding = 0,
			.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
			.descriptorCount = 1,
			.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
			.pImmutableSamplers = nullptr
		},
		VkDescriptorSetLayoutBinding {
			.binding = 1,
			.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
			.descriptorCount = 1,
			.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
			.pImmutableSamplers = nullptr
		},
		VkDescriptorSetLayoutBinding {
			.binding = 2,
			.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
			.descriptorCount = 1,
			.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
			.pImmutableSamplers = nullptr
		},
		VkDescriptorSetLayoutBinding {
			.binding = 3,
			.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
			.descriptorCount = 1,
			.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
			.pImmutableSamplers = nullptr
		}
	};
	const VkDescriptorSetLayoutCreateInfo descriptorInfo {
		.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
		.pNext = nullptr,
		.flags = 0,
		.bindingCount = static_cast<std::uint32_t>(bindings.size()),
		.pBindings = bindings.data()
	};
	VkResult result = vkCreateDescriptorSetLayout(this->device.handle(), &descriptorInfo, nullptr,
		&this->descriptorLayout);

	if (result != VK_SUCCESS) {
		throw std::runtime_error("Failed to create a Vulkan visibility descriptor layout: " + std::to_string(result));
	}

	const VkPipelineLayoutCreateInfo pipelineInfo {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
		.pNext = nullptr,
		.flags = 0,
		.setLayoutCount = 1,
		.pSetLayouts = &this->descriptorLayout,
		.pushConstantRangeCount = 0,
		.pPushConstantRanges = nullptr
	};
	result = vkCreatePipelineLayout(this->device.handle(), &pipelineInfo, nullptr, &this->pipelineLayout);

	if (result != VK_SUCCESS) {
		throw std::runtime_error("Failed to create a Vulkan visibility pipeline layout: " + std::to_string(result));
	}
}

void VulkanVisibilityPass::create_sampler() {
	const VkSamplerCreateInfo createInfo {
		.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
		.pNext = nullptr,
		.flags = 0,
		.magFilter = VK_FILTER_NEAREST,
		.minFilter = VK_FILTER_NEAREST,
		.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
		.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
		.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
		.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
		.mipLodBias = 0.0F,
		.anisotropyEnable = VK_FALSE,
		.maxAnisotropy = 1.0F,
		.compareEnable = VK_FALSE,
		.compareOp = VK_COMPARE_OP_NEVER,
		.minLod = 0.0F,
		.maxLod = static_cast<float>(this->depthPyramid.mip_count() - 1),
		.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK,
		.unnormalizedCoordinates = VK_FALSE
	};
	const VkResult result = vkCreateSampler(this->device.handle(), &createInfo, nullptr, &this->sampler);

	if (result != VK_SUCCESS) {
		throw std::runtime_error("Failed to create a Vulkan visibility sampler: " + std::to_string(result));
	}
}

void VulkanVisibilityPass::create_slots(const VulkanDepthPyramid& depthPyramid, const std::size_t imageCount) {
	const std::array<VkDescriptorPoolSize, 3> sizes {
		VkDescriptorPoolSize {
			.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
			.descriptorCount = static_cast<std::uint32_t>(imageCount)
		},
		VkDescriptorPoolSize {
			.type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
			.descriptorCount = static_cast<std::uint32_t>(imageCount)
		},
		VkDescriptorPoolSize {
			.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
			.descriptorCount = static_cast<std::uint32_t>(imageCount * 2)
		}
	};
	const VkDescriptorPoolCreateInfo poolInfo {
		.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
		.pNext = nullptr,
		.flags = 0,
		.maxSets = static_cast<std::uint32_t>(imageCount),
		.poolSizeCount = static_cast<std::uint32_t>(sizes.size()),
		.pPoolSizes = sizes.data()
	};
	VkResult result = vkCreateDescriptorPool(this->device.handle(), &poolInfo, nullptr, &this->descriptorPool);

	if (result != VK_SUCCESS) {
		throw std::runtime_error("Failed to create a Vulkan visibility descriptor pool: " + std::to_string(result));
	}

	const std::vector<VkDescriptorSetLayout> layouts(imageCount, this->descriptorLayout);
	std::vector<VkDescriptorSet> descriptors(imageCount);
	const VkDescriptorSetAllocateInfo allocateInfo {
		.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
		.pNext = nullptr,
		.descriptorPool = this->descriptorPool,
		.descriptorSetCount = static_cast<std::uint32_t>(imageCount),
		.pSetLayouts = layouts.data()
	};
	result = vkAllocateDescriptorSets(this->device.handle(), &allocateInfo, descriptors.data());

	if (result != VK_SUCCESS) {
		throw std::runtime_error("Failed to allocate Vulkan visibility descriptor sets: " + std::to_string(result));
	}

	this->slots.resize(imageCount);

	for (std::size_t index = 0; index < imageCount; ++index) {
		Slot& slot = this->slots[index];
		slot.descriptor = descriptors[index];
		slot.settings = std::make_unique<VulkanBuffer>(this->device, sizeof(Settings),
			VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
			VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
		slot.mappedSettings = static_cast<Settings*>(slot.settings->map());
		this->resize_slot(slot, 1);
		this->update_descriptor(slot, depthPyramid.view(index));
	}
}

void VulkanVisibilityPass::resize_slot(Slot& slot, const std::size_t required) {
	if (slot.capacity >= required) {
		return;
	}

	slot.capacity = buffer_capacity(required);
	slot.bounds = std::make_unique<VulkanBuffer>(this->device, slot.capacity * sizeof(Bounds),
		VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
	slot.visibility = std::make_unique<VulkanBuffer>(this->device, slot.capacity * sizeof(std::uint32_t),
		VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
	slot.mappedBounds = static_cast<Bounds*>(slot.bounds->map());
	slot.mappedVisibility = static_cast<std::uint32_t*>(slot.visibility->map());
	slot.boundsRevision = 0;

	if (slot.descriptor != VK_NULL_HANDLE) {
		const std::size_t index = static_cast<std::size_t>(&slot - this->slots.data());
		this->update_descriptor(slot, this->depthPyramid.view(index));
	}
}

void VulkanVisibilityPass::update_descriptor(Slot& slot, const VkImageView depthView) {
	const VkDescriptorImageInfo
		depth {.sampler = this->sampler, .imageView = depthView, .imageLayout = VK_IMAGE_LAYOUT_GENERAL};
	const VkDescriptorBufferInfo settings {.buffer = slot.settings->handle(), .offset = 0, .range = sizeof(Settings)};
	const VkDescriptorBufferInfo
		bounds {.buffer = slot.bounds->handle(), .offset = 0, .range = slot.capacity * sizeof(Bounds)};
	const VkDescriptorBufferInfo
		visibility {.buffer = slot.visibility->handle(), .offset = 0, .range = slot.capacity * sizeof(std::uint32_t)};
	const std::array<VkWriteDescriptorSet, 4> writes {
		VkWriteDescriptorSet {
			.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
			.pNext = nullptr,
			.dstSet = slot.descriptor,
			.dstBinding = 0,
			.dstArrayElement = 0,
			.descriptorCount = 1,
			.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
			.pImageInfo = &depth,
			.pBufferInfo = nullptr,
			.pTexelBufferView = nullptr
		},
		VkWriteDescriptorSet {
			.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
			.pNext = nullptr,
			.dstSet = slot.descriptor,
			.dstBinding = 1,
			.dstArrayElement = 0,
			.descriptorCount = 1,
			.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
			.pImageInfo = nullptr,
			.pBufferInfo = &settings,
			.pTexelBufferView = nullptr
		},
		VkWriteDescriptorSet {
			.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
			.pNext = nullptr,
			.dstSet = slot.descriptor,
			.dstBinding = 2,
			.dstArrayElement = 0,
			.descriptorCount = 1,
			.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
			.pImageInfo = nullptr,
			.pBufferInfo = &bounds,
			.pTexelBufferView = nullptr
		},
		VkWriteDescriptorSet {
			.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
			.pNext = nullptr,
			.dstSet = slot.descriptor,
			.dstBinding = 3,
			.dstArrayElement = 0,
			.descriptorCount = 1,
			.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
			.pImageInfo = nullptr,
			.pBufferInfo = &visibility,
			.pTexelBufferView = nullptr
		}
	};
	vkUpdateDescriptorSets(this->device.handle(), static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
}

void VulkanVisibilityPass::reset_visibility(const std::size_t instanceCount, const std::uint64_t clusterRevision) {
	this->pendingVisibility.assign(instanceCount, 1);

	if (this->pendingVisibility != this->instanceVisibility) {
		this->instanceVisibility.swap(this->pendingVisibility);
		++this->visibilityRevision;
	}

	this->occlusionHistory.clear();
	this->membershipCounts.clear();
	this->membershipRevision = clusterRevision;
	this->hasOcclusionHistory = false;
	this->nextProbe = {};
}

void VulkanVisibilityPass::destroy() noexcept {
	this->slots.clear();

	if (this->pipeline != VK_NULL_HANDLE) {
		vkDestroyPipeline(this->device.handle(), this->pipeline, nullptr);
		this->pipeline = VK_NULL_HANDLE;
	}

	if (this->pipelineLayout != VK_NULL_HANDLE) {
		vkDestroyPipelineLayout(this->device.handle(), this->pipelineLayout, nullptr);
		this->pipelineLayout = VK_NULL_HANDLE;
	}

	if (this->descriptorPool != VK_NULL_HANDLE) {
		vkDestroyDescriptorPool(this->device.handle(), this->descriptorPool, nullptr);
		this->descriptorPool = VK_NULL_HANDLE;
	}

	if (this->descriptorLayout != VK_NULL_HANDLE) {
		vkDestroyDescriptorSetLayout(this->device.handle(), this->descriptorLayout, nullptr);
		this->descriptorLayout = VK_NULL_HANDLE;
	}

	if (this->sampler != VK_NULL_HANDLE) {
		vkDestroySampler(this->device.handle(), this->sampler, nullptr);
		this->sampler = VK_NULL_HANDLE;
	}
}

}
