#include "Render/Vulkan/uniform.hpp"

#include "Render/Vulkan/buffer.hpp"
#include "Render/Vulkan/device.hpp"
#include "Render/frame.hpp"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace Northrend {

namespace {

Matrix4 surface_matrix(VkSurfaceTransformFlagBitsKHR surfaceTransform) {
	Matrix4 transform;

	switch (surfaceTransform) {
	case VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR:
		transform
			.values = {0.0F, 1.0F, 0.0F, 0.0F, -1.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 0.0F, 0.0F, 1.0F};
		break;
	case VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR:
		transform.values =
			{-1.0F, 0.0F, 0.0F, 0.0F, 0.0F, -1.0F, 0.0F, 0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 0.0F, 0.0F, 1.0F};
		break;
	case VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR:
		transform
			.values = {0.0F, -1.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 0.0F, 0.0F, 1.0F};
		break;
	case VK_SURFACE_TRANSFORM_HORIZONTAL_MIRROR_BIT_KHR:
		transform.values[0] = -1.0F;
		break;
	case VK_SURFACE_TRANSFORM_HORIZONTAL_MIRROR_ROTATE_90_BIT_KHR:
		transform.values =
			{0.0F, -1.0F, 0.0F, 0.0F, -1.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 0.0F, 0.0F, 1.0F};
		break;
	case VK_SURFACE_TRANSFORM_HORIZONTAL_MIRROR_ROTATE_180_BIT_KHR:
		transform.values[5] = -1.0F;
		break;
	case VK_SURFACE_TRANSFORM_HORIZONTAL_MIRROR_ROTATE_270_BIT_KHR:
		transform
			.values = {0.0F, 1.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 0.0F, 0.0F, 1.0F};
		break;
	default:
		break;
	}

	return transform;
}

}

VulkanFrameUniform::VulkanFrameUniform(VulkanDevice& device, VkExtent2D extent, VkSurfaceTransformFlagBitsKHR transform,
	std::size_t imageCount) :
	device(device), aspect(static_cast<float>(extent.width) / static_cast<float>(extent.height)),
	surfaceMatrix(surface_matrix(transform)), rotateProjection(transform != VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) {
	try {
		this->create_layout();
		this->create_descriptors(imageCount);
	} catch (...) {
		this->destroy();
		throw;
	}
}

VulkanFrameUniform::~VulkanFrameUniform() {
	this->destroy();
}

const Matrix4& VulkanFrameUniform::update(std::size_t imageIndex, const RenderFrame& frame) {
	if (!this->initialized || frame.cameraRevision != this->cameraRevision) {
		Matrix4 projection = frame.camera.projection(this->aspect);
		// Vulkan framebuffer coordinates use the opposite vertical direction.
		projection.values[5] *= -1.0F;

		if (this->rotateProjection) {
			projection = this->surfaceMatrix * projection;
		}
		this->data.viewProjection = projection * frame.view;
		this->cameraRevision = frame.cameraRevision;
		++this->uploadRevision;
	}

	const auto& light = frame.light;
	if (!this->initialized || light.revision != this->lightRevision) {
		const auto& direction = light.direction;
		const float length = std::sqrt(
			direction.x * direction.x + direction.y * direction.y + direction.z * direction.z);
		const float scale = length > 0.0F ? 1.0F / length : 0.0F;
		this->data.directionAmbient = {direction.x * scale, direction.y * scale, direction.z * scale, light.ambient};
		this->data.colorIntensity = {light.color.x, light.color.y, light.color.z, light.intensity};
		this->lightRevision = light.revision;
		++this->uploadRevision;
	}
	this->initialized = true;
	Buffer& buffer = this->buffers[imageIndex];

	if (buffer.uploadRevision != this->uploadRevision) {
		std::memcpy(buffer.mapped, &this->data, sizeof(this->data));
		buffer.uploadRevision = this->uploadRevision;
	}
	return this->data.viewProjection;
}

void VulkanFrameUniform::bind(VkCommandBuffer commandBuffer, VkPipelineLayout pipelineLayout,
	std::size_t imageIndex) const noexcept {
	vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout, 0, 1,
		&this->descriptorSets[imageIndex], 0, nullptr);
}

VkDescriptorSetLayout VulkanFrameUniform::descriptor_layout() const noexcept {
	return this->descriptorLayout;
}

void VulkanFrameUniform::create_layout() {
	const VkDescriptorSetLayoutBinding frameBinding {
		.binding = 0,
		.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
		.descriptorCount = 1,
		.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
		.pImmutableSamplers = nullptr
	};
	const VkDescriptorSetLayoutCreateInfo createInfo {
		.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
		.pNext = nullptr,
		.flags = 0,
		.bindingCount = 1,
		.pBindings = &frameBinding
	};
	const VkResult result = vkCreateDescriptorSetLayout(this->device.handle(), &createInfo, nullptr,
		&this->descriptorLayout);

	if (result != VK_SUCCESS) {
		throw std::runtime_error("Failed to create the Vulkan frame descriptor layout: " + std::to_string(result));
	}
}

void VulkanFrameUniform::create_descriptors(std::size_t imageCount) {
	this->buffers.resize(imageCount);
	const std::uint32_t descriptorCount = static_cast<std::uint32_t>(this->buffers.size());
	const VkDescriptorPoolSize poolSize {.type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .descriptorCount = descriptorCount};
	const VkDescriptorPoolCreateInfo poolInfo {
		.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
		.pNext = nullptr,
		.flags = 0,
		.maxSets = descriptorCount,
		.poolSizeCount = 1,
		.pPoolSizes = &poolSize
	};
	VkResult result = vkCreateDescriptorPool(this->device.handle(), &poolInfo, nullptr, &this->descriptorPool);

	if (result != VK_SUCCESS) {
		throw std::runtime_error("Failed to create the Vulkan frame descriptor pool: " + std::to_string(result));
	}

	const std::vector<VkDescriptorSetLayout> layouts(this->buffers.size(), this->descriptorLayout);
	this->descriptorSets.resize(this->buffers.size());

	const VkDescriptorSetAllocateInfo allocationInfo {
		.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
		.pNext = nullptr,
		.descriptorPool = this->descriptorPool,
		.descriptorSetCount = descriptorCount,
		.pSetLayouts = layouts.data()
	};
	result = vkAllocateDescriptorSets(this->device.handle(), &allocationInfo, this->descriptorSets.data());

	if (result != VK_SUCCESS) {
		throw std::runtime_error("Failed to allocate Vulkan frame descriptors: " + std::to_string(result));
	}

	for (std::size_t index = 0; index < this->buffers.size(); ++index) {
		auto& slot = this->buffers[index];
		slot.buffer = std::make_unique<VulkanBuffer>(this->device, sizeof(Data), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
			VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
		slot.mapped = slot.buffer->map();
		const VkDescriptorBufferInfo bufferInfo {.buffer = slot.buffer->handle(), .offset = 0, .range = sizeof(Data)};
		const VkWriteDescriptorSet write {
			.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
			.pNext = nullptr,
			.dstSet = this->descriptorSets[index],
			.dstBinding = 0,
			.dstArrayElement = 0,
			.descriptorCount = 1,
			.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
			.pImageInfo = nullptr,
			.pBufferInfo = &bufferInfo,
			.pTexelBufferView = nullptr
		};
		vkUpdateDescriptorSets(this->device.handle(), 1, &write, 0, nullptr);
	}
}

void VulkanFrameUniform::destroy() noexcept {
	if (this->descriptorPool != VK_NULL_HANDLE) {
		vkDestroyDescriptorPool(this->device.handle(), this->descriptorPool, nullptr);
		this->descriptorPool = VK_NULL_HANDLE;
	}
	this->descriptorSets.clear();
	this->buffers.clear();

	if (this->descriptorLayout != VK_NULL_HANDLE) {
		vkDestroyDescriptorSetLayout(this->device.handle(), this->descriptorLayout, nullptr);
		this->descriptorLayout = VK_NULL_HANDLE;
	}
}

}
