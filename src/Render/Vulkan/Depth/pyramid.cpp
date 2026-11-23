#include "Render/Vulkan/Depth/pyramid.hpp"

#include "Render/Vulkan/Shader/module.hpp"
#include "Render/Vulkan/Shader/Depth/pyramid.hpp"
#include "Render/Vulkan/device.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace Northrend {

VulkanDepthPyramid::VulkanDepthPyramid(VulkanDevice& device, const VkExtent2D extent,
	const std::span<const VkImageView> depthViews) :
	device(device), sourceExtent(extent),
	pyramidExtent(VkExtent2D {.width = std::max(extent.width / 2, 1U), .height = std::max(extent.height / 2, 1U)}),
	mipCount(std::bit_width(std::max(this->pyramidExtent.width, this->pyramidExtent.height))) {
	if (depthViews.empty()) {
		throw std::invalid_argument("A Vulkan depth pyramid requires at least one depth image");
	}

	VkFormatProperties properties;
	vkGetPhysicalDeviceFormatProperties(this->device.physical(), VK_FORMAT_R32_SFLOAT, &properties);
	constexpr VkFormatFeatureFlags required = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT;

	if ((properties.optimalTilingFeatures & required) != required) {
		throw std::runtime_error("Vulkan device does not support R32 depth pyramids");
	}

	try {
		this->create_layout();
		this->create_sampler();
		this->create_images(depthViews.size());
		this->initialize_images();
		this->create_descriptors(depthViews);
		this->pipeline = create_compute_pipeline(this->device.handle(), this->pipelineLayout,
			VulkanShader::DepthPyramid);
	} catch (...) {
		this->destroy();
		throw;
	}
}

VulkanDepthPyramid::~VulkanDepthPyramid() {
	this->destroy();
}

VkImageView VulkanDepthPyramid::view(const std::size_t imageIndex) const noexcept {
	return this->images[imageIndex].view;
}

VkExtent2D VulkanDepthPyramid::extent() const noexcept {
	return this->pyramidExtent;
}

std::uint32_t VulkanDepthPyramid::mip_count() const noexcept {
	return this->mipCount;
}

void VulkanDepthPyramid::record(const VkCommandBuffer commandBuffer, const std::size_t imageIndex) const noexcept {
	vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, this->pipeline);
	VkExtent2D source = this->sourceExtent;
	VkExtent2D destination = this->pyramidExtent;
	const Image& image = this->images[imageIndex];

	for (std::uint32_t mip = 0; mip < this->mipCount; ++mip) {
		const VkDescriptorSet descriptor = this->descriptors[imageIndex * this->mipCount + mip];
		const std::array<std::int32_t, 2> settings {
			static_cast<std::int32_t>(source.width), static_cast<std::int32_t>(source.height)
		};
		vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, this->pipelineLayout, 0, 1, &descriptor,
			0, nullptr);
		vkCmdPushConstants(commandBuffer, this->pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(settings),
			settings.data());
		vkCmdDispatch(commandBuffer, (destination.width + 7) / 8, (destination.height + 7) / 8, 1);

		const VkImageMemoryBarrier barrier {
			.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
			.pNext = nullptr,
			.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
			.dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
			.oldLayout = VK_IMAGE_LAYOUT_GENERAL,
			.newLayout = VK_IMAGE_LAYOUT_GENERAL,
			.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
			.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
			.image = image.handle,
			.subresourceRange = VkImageSubresourceRange {
				.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
				.baseMipLevel = mip,
				.levelCount = 1,
				.baseArrayLayer = 0,
				.layerCount = 1
			}
		};
		vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
			0, 0, nullptr, 0, nullptr, 1, &barrier);
		source = destination;
		destination.width = std::max(source.width / 2, 1U);
		destination.height = std::max(source.height / 2, 1U);
	}
}

void VulkanDepthPyramid::create_layout() {
	const std::array<VkDescriptorSetLayoutBinding, 2> bindings {
		VkDescriptorSetLayoutBinding {
			.binding = 0,
			.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
			.descriptorCount = 1,
			.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
			.pImmutableSamplers = nullptr
		},
		VkDescriptorSetLayoutBinding {
			.binding = 1,
			.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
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
		throw std::runtime_error(
			"Failed to create a Vulkan depth pyramid descriptor layout: " + std::to_string(result));
	}

	const VkPushConstantRange
		pushConstants {.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT, .offset = 0, .size = sizeof(std::int32_t) * 2};
	const VkPipelineLayoutCreateInfo pipelineInfo {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
		.pNext = nullptr,
		.flags = 0,
		.setLayoutCount = 1,
		.pSetLayouts = &this->descriptorLayout,
		.pushConstantRangeCount = 1,
		.pPushConstantRanges = &pushConstants
	};
	result = vkCreatePipelineLayout(this->device.handle(), &pipelineInfo, nullptr, &this->pipelineLayout);

	if (result != VK_SUCCESS) {
		throw std::runtime_error("Failed to create a Vulkan depth pyramid pipeline layout: " + std::to_string(result));
	}
}

void VulkanDepthPyramid::create_sampler() {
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
		.maxLod = 0.0F,
		.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK,
		.unnormalizedCoordinates = VK_FALSE
	};
	const VkResult result = vkCreateSampler(this->device.handle(), &createInfo, nullptr, &this->sampler);

	if (result != VK_SUCCESS) {
		throw std::runtime_error("Failed to create a Vulkan depth pyramid sampler: " + std::to_string(result));
	}
}

void VulkanDepthPyramid::create_images(const std::size_t imageCount) {
	this->images.resize(imageCount);

	for (Image& image : this->images) {
		const VkImageCreateInfo imageInfo {
			.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
			.pNext = nullptr,
			.flags = 0,
			.imageType = VK_IMAGE_TYPE_2D,
			.format = VK_FORMAT_R32_SFLOAT,
			.extent = VkExtent3D {.width = this->pyramidExtent.width, .height = this->pyramidExtent.height, .depth = 1},
			.mipLevels = this->mipCount,
			.arrayLayers = 1,
			.samples = VK_SAMPLE_COUNT_1_BIT,
			.tiling = VK_IMAGE_TILING_OPTIMAL,
			.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT,
			.sharingMode = VK_SHARING_MODE_EXCLUSIVE,
			.queueFamilyIndexCount = 0,
			.pQueueFamilyIndices = nullptr,
			.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED
		};
		VkResult result = vkCreateImage(this->device.handle(), &imageInfo, nullptr, &image.handle);

		if (result != VK_SUCCESS) {
			throw std::runtime_error("Failed to create a Vulkan depth pyramid image: " + std::to_string(result));
		}

		VkMemoryRequirements requirements;
		vkGetImageMemoryRequirements(this->device.handle(), image.handle, &requirements);
		const VkMemoryAllocateInfo allocationInfo {
			.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
			.pNext = nullptr,
			.allocationSize = requirements.size,
			.memoryTypeIndex = this->device.memory_type(requirements.memoryTypeBits,
				VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)
		};
		result = vkAllocateMemory(this->device.handle(), &allocationInfo, nullptr, &image.memory);

		if (result != VK_SUCCESS) {
			throw std::runtime_error("Failed to allocate Vulkan depth pyramid memory: " + std::to_string(result));
		}

		result = vkBindImageMemory(this->device.handle(), image.handle, image.memory, 0);

		if (result != VK_SUCCESS) {
			throw std::runtime_error("Failed to bind Vulkan depth pyramid memory: " + std::to_string(result));
		}

		const VkImageViewCreateInfo pyramidViewInfo {
			.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
			.pNext = nullptr,
			.flags = 0,
			.image = image.handle,
			.viewType = VK_IMAGE_VIEW_TYPE_2D,
			.format = VK_FORMAT_R32_SFLOAT,
			.components =
				VkComponentMapping {
					.r = VK_COMPONENT_SWIZZLE_IDENTITY,
					.g = VK_COMPONENT_SWIZZLE_IDENTITY,
					.b = VK_COMPONENT_SWIZZLE_IDENTITY,
					.a = VK_COMPONENT_SWIZZLE_IDENTITY
				},
			.subresourceRange = VkImageSubresourceRange {
				.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
				.baseMipLevel = 0,
				.levelCount = this->mipCount,
				.baseArrayLayer = 0,
				.layerCount = 1
			}
		};
		result = vkCreateImageView(this->device.handle(), &pyramidViewInfo, nullptr, &image.view);

		if (result != VK_SUCCESS) {
			throw std::runtime_error(
				"Failed to create a Vulkan depth pyramid sampling view: " + std::to_string(result));
		}

		image.views.reserve(this->mipCount);

		for (std::uint32_t mip = 0; mip < this->mipCount; ++mip) {
			const VkImageViewCreateInfo viewInfo {
				.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
				.pNext = nullptr,
				.flags = 0,
				.image = image.handle,
				.viewType = VK_IMAGE_VIEW_TYPE_2D,
				.format = VK_FORMAT_R32_SFLOAT,
				.components =
					VkComponentMapping {
						.r = VK_COMPONENT_SWIZZLE_IDENTITY,
						.g = VK_COMPONENT_SWIZZLE_IDENTITY,
						.b = VK_COMPONENT_SWIZZLE_IDENTITY,
						.a = VK_COMPONENT_SWIZZLE_IDENTITY
					},
				.subresourceRange = VkImageSubresourceRange {
					.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
					.baseMipLevel = mip,
					.levelCount = 1,
					.baseArrayLayer = 0,
					.layerCount = 1
				}
			};
			VkImageView view = VK_NULL_HANDLE;
			result = vkCreateImageView(this->device.handle(), &viewInfo, nullptr, &view);

			if (result != VK_SUCCESS) {
				throw std::runtime_error("Failed to create a Vulkan depth pyramid view: " + std::to_string(result));
			}

			image.views.push_back(view);
		}
	}
}

void VulkanDepthPyramid::initialize_images() {
	VkCommandPool pool = VK_NULL_HANDLE;
	const VkCommandPoolCreateInfo poolInfo {
		.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
		.pNext = nullptr,
		.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT,
		.queueFamilyIndex = this->device.graphics_family()
	};
	VkResult result = vkCreateCommandPool(this->device.handle(), &poolInfo, nullptr, &pool);

	if (result != VK_SUCCESS) {
		throw std::runtime_error("Failed to create a Vulkan depth pyramid command pool: " + std::to_string(result));
	}

	try {
		VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
		const VkCommandBufferAllocateInfo allocateInfo {
			.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
			.pNext = nullptr,
			.commandPool = pool,
			.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
			.commandBufferCount = 1
		};
		result = vkAllocateCommandBuffers(this->device.handle(), &allocateInfo, &commandBuffer);

		if (result != VK_SUCCESS) {
			throw std::runtime_error(
				"Failed to allocate a Vulkan depth pyramid command buffer: " + std::to_string(result));
		}

		const VkCommandBufferBeginInfo beginInfo {
			.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
			.pNext = nullptr,
			.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
			.pInheritanceInfo = nullptr
		};
		result = vkBeginCommandBuffer(commandBuffer, &beginInfo);

		if (result != VK_SUCCESS) {
			throw std::runtime_error(
				"Failed to begin a Vulkan depth pyramid command buffer: " + std::to_string(result));
		}

		std::vector<VkImageMemoryBarrier> barriers;
		barriers.reserve(this->images.size());

		for (const Image& image : this->images) {
			barriers.push_back(VkImageMemoryBarrier {
				.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
				.pNext = nullptr,
				.srcAccessMask = 0,
				.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
				.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
				.newLayout = VK_IMAGE_LAYOUT_GENERAL,
				.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
				.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
				.image = image.handle,
				.subresourceRange = VkImageSubresourceRange {
					.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
					.baseMipLevel = 0,
					.levelCount = this->mipCount,
					.baseArrayLayer = 0,
					.layerCount = 1
				}
			});
		}

		vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0,
			0, nullptr, 0, nullptr, static_cast<std::uint32_t>(barriers.size()), barriers.data());
		result = vkEndCommandBuffer(commandBuffer);

		if (result != VK_SUCCESS) {
			throw std::runtime_error("Failed to end a Vulkan depth pyramid command buffer: " + std::to_string(result));
		}

		const VkSubmitInfo submitInfo {
			.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
			.pNext = nullptr,
			.waitSemaphoreCount = 0,
			.pWaitSemaphores = nullptr,
			.pWaitDstStageMask = nullptr,
			.commandBufferCount = 1,
			.pCommandBuffers = &commandBuffer,
			.signalSemaphoreCount = 0,
			.pSignalSemaphores = nullptr
		};
		result = vkQueueSubmit(this->device.graphics_queue(), 1, &submitInfo, VK_NULL_HANDLE);

		if (result != VK_SUCCESS) {
			throw std::runtime_error("Failed to initialize Vulkan depth pyramid images: " + std::to_string(result));
		}

		result = vkQueueWaitIdle(this->device.graphics_queue());

		if (result != VK_SUCCESS) {
			throw std::runtime_error(
				"Failed to wait for Vulkan depth pyramid initialization: " + std::to_string(result));
		}
	} catch (...) {
		vkDestroyCommandPool(this->device.handle(), pool, nullptr);
		throw;
	}

	vkDestroyCommandPool(this->device.handle(), pool, nullptr);
}

void VulkanDepthPyramid::create_descriptors(const std::span<const VkImageView> depthViews) {
	const std::uint32_t descriptorCount = static_cast<std::uint32_t>(this->images.size()) * this->mipCount;
	const std::array<VkDescriptorPoolSize, 2> sizes {
		VkDescriptorPoolSize {.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = descriptorCount},
		VkDescriptorPoolSize {.type = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .descriptorCount = descriptorCount}
	};
	const VkDescriptorPoolCreateInfo poolInfo {
		.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
		.pNext = nullptr,
		.flags = 0,
		.maxSets = descriptorCount,
		.poolSizeCount = static_cast<std::uint32_t>(sizes.size()),
		.pPoolSizes = sizes.data()
	};
	VkResult result = vkCreateDescriptorPool(this->device.handle(), &poolInfo, nullptr, &this->descriptorPool);

	if (result != VK_SUCCESS) {
		throw std::runtime_error("Failed to create a Vulkan depth pyramid descriptor pool: " + std::to_string(result));
	}

	std::vector<VkDescriptorSetLayout> layouts(descriptorCount, this->descriptorLayout);
	this->descriptors.resize(descriptorCount);
	const VkDescriptorSetAllocateInfo allocateInfo {
		.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
		.pNext = nullptr,
		.descriptorPool = this->descriptorPool,
		.descriptorSetCount = descriptorCount,
		.pSetLayouts = layouts.data()
	};
	result = vkAllocateDescriptorSets(this->device.handle(), &allocateInfo, this->descriptors.data());

	if (result != VK_SUCCESS) {
		throw std::runtime_error("Failed to allocate Vulkan depth pyramid descriptor sets: " + std::to_string(result));
	}

	for (std::size_t imageIndex = 0; imageIndex < this->images.size(); ++imageIndex) {
		const Image& image = this->images[imageIndex];

		for (std::uint32_t mip = 0; mip < this->mipCount; ++mip) {
			const VkDescriptorImageInfo source {
				.sampler = this->sampler,
				.imageView = mip == 0 ? depthViews[imageIndex] : image.views[mip - 1],
				.imageLayout = mip == 0 ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_GENERAL
			};
			const VkDescriptorImageInfo destination {
				.sampler = VK_NULL_HANDLE,
				.imageView = image.views[mip],
				.imageLayout = VK_IMAGE_LAYOUT_GENERAL
			};
			const VkDescriptorSet descriptor = this->descriptors[imageIndex * this->mipCount + mip];
			const std::array<VkWriteDescriptorSet, 2> writes {
				VkWriteDescriptorSet {
					.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
					.pNext = nullptr,
					.dstSet = descriptor,
					.dstBinding = 0,
					.dstArrayElement = 0,
					.descriptorCount = 1,
					.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
					.pImageInfo = &source,
					.pBufferInfo = nullptr,
					.pTexelBufferView = nullptr
				},
				VkWriteDescriptorSet {
					.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
					.pNext = nullptr,
					.dstSet = descriptor,
					.dstBinding = 1,
					.dstArrayElement = 0,
					.descriptorCount = 1,
					.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
					.pImageInfo = &destination,
					.pBufferInfo = nullptr,
					.pTexelBufferView = nullptr
				}
			};
			vkUpdateDescriptorSets(this->device.handle(), static_cast<std::uint32_t>(writes.size()), writes.data(), 0,
				nullptr);
		}
	}
}

void VulkanDepthPyramid::destroy() noexcept {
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

	for (Image& image : this->images) {
		for (VkImageView view : image.views) {
			vkDestroyImageView(this->device.handle(), view, nullptr);
		}

		if (image.view != VK_NULL_HANDLE) {
			vkDestroyImageView(this->device.handle(), image.view, nullptr);
		}

		if (image.handle != VK_NULL_HANDLE) {
			vkDestroyImage(this->device.handle(), image.handle, nullptr);
		}

		if (image.memory != VK_NULL_HANDLE) {
			vkFreeMemory(this->device.handle(), image.memory, nullptr);
		}
	}

	this->descriptors.clear();
	this->images.clear();
}

}
