#include "Render/Vulkan/Texture/texture.hpp"

#include "Render/Vulkan/result.hpp"
#include "Render/Vulkan/device.hpp"
#include "Render/Vulkan/Texture/allocator.hpp"

#ifdef NORTHREND_GPU_PROFILING
#include <chrono>
#endif

#include <array>
#include <limits>
#include <stdexcept>

namespace Northrend {

VulkanTexture::VulkanTexture(VulkanDevice& device, VulkanTextureAllocator& allocator, const TextureFormat format,
	const std::uint32_t width, const std::uint32_t height, const std::uint32_t layers, const std::size_t mipCount,
	const bool array, const std::size_t cutoutMipCount, const VkImageUsageFlags usage) :
	device(device), allocator(allocator) {
	if (width == 0 || height == 0 || layers == 0 || mipCount == 0 ||
		mipCount > std::numeric_limits<std::uint32_t>::max()) {
		throw std::invalid_argument("Vulkan texture dimensions are invalid");
	}

	const VkFormat vkFormat = vulkan_format(format);
	VkFormatProperties properties;
	vkGetPhysicalDeviceFormatProperties(this->device.physical(), vkFormat, &properties);

	if ((properties.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) == 0) {
		throw std::runtime_error("Vulkan device does not support the requested sampled texture format");
	}

	if ((usage & VK_IMAGE_USAGE_STORAGE_BIT) != 0 &&
		(properties.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) == 0) {
		throw std::runtime_error("Vulkan device does not support the requested storage texture format");
	}

	const std::array<std::uint32_t, 2> queueFamilies {this->device.graphics_family(), this->device.transfer_family()};
	const bool shared = this->device.dedicated_transfer_queue();
	const VkImageCreateInfo imageInfo {
		.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
		.pNext = nullptr,
		.flags = 0,
		.imageType = VK_IMAGE_TYPE_2D,
		.format = vkFormat,
		.extent = VkExtent3D {.width = width, .height = height, .depth = 1},
		.mipLevels = static_cast<std::uint32_t>(mipCount),
		.arrayLayers = layers,
		.samples = VK_SAMPLE_COUNT_1_BIT,
		.tiling = VK_IMAGE_TILING_OPTIMAL,
		.usage = usage,
		.sharingMode = shared ? VK_SHARING_MODE_CONCURRENT : VK_SHARING_MODE_EXCLUSIVE,
		.queueFamilyIndexCount = shared ? static_cast<std::uint32_t>(queueFamilies.size()) : 0,
		.pQueueFamilyIndices = shared ? queueFamilies.data() : nullptr,
		.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED
	};
#ifdef NORTHREND_GPU_PROFILING
	const auto imageStart = std::chrono::steady_clock::now();
#endif
	VkResult result = vkCreateImage(this->device.handle(), &imageInfo, nullptr, &this->image);
#ifdef NORTHREND_GPU_PROFILING
	this->imageCreationTime =
		std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - imageStart).count();
#endif

	check_vulkan(result, "Failed to create Vulkan texture image");

	try {
		VkMemoryRequirements requirements;
		bool dedicated = false;

		if (vkGetImageMemoryRequirements2 != nullptr) {
			VkMemoryDedicatedRequirements dedicatedRequirements {
				.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_REQUIREMENTS,
				.pNext = nullptr,
				.prefersDedicatedAllocation = VK_FALSE,
				.requiresDedicatedAllocation = VK_FALSE
			};
			VkMemoryRequirements2 requirements2 {
				.sType = VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2,
				.pNext = &dedicatedRequirements,
				.memoryRequirements = {}
			};
			const VkImageMemoryRequirementsInfo2 requirementsInfo {
				.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_REQUIREMENTS_INFO_2,
				.pNext = nullptr,
				.image = this->image
			};
			vkGetImageMemoryRequirements2(this->device.handle(), &requirementsInfo, &requirements2);
			requirements = requirements2.memoryRequirements;
			dedicated = dedicatedRequirements.requiresDedicatedAllocation == VK_TRUE;
		} else {
			vkGetImageMemoryRequirements(this->device.handle(), this->image, &requirements);
		}

		this->allocation = this->allocator.allocate(requirements, this->image, dedicated);
		check_vulkan(vkBindImageMemory(this->device.handle(), this->image, this->allocator.memory(this->allocation),
						 this->allocation.offset),
			"Failed to bind Vulkan texture memory");

		VkImageViewCreateInfo viewInfo {
			.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
			.pNext = nullptr,
			.flags = 0,
			.image = this->image,
			.viewType = array ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D,
			.format = vkFormat,
			.components = {},
			.subresourceRange = VkImageSubresourceRange {
				.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
				.baseMipLevel = 0,
				.levelCount = static_cast<std::uint32_t>(mipCount),
				.baseArrayLayer = 0,
				.layerCount = layers
			}
		};
		check_vulkan(vkCreateImageView(this->device.handle(), &viewInfo, nullptr, &this->imageView),
			"Failed to create Vulkan texture view");

		if (cutoutMipCount < mipCount) {
			viewInfo.subresourceRange.levelCount = static_cast<std::uint32_t>(cutoutMipCount);
			check_vulkan(vkCreateImageView(this->device.handle(), &viewInfo, nullptr, &this->cutoutView),
				"Failed to create Vulkan cutout texture view");
		}
	} catch (...) {
		this->destroy();
		throw;
	}
}

VulkanTexture::~VulkanTexture() {
	this->destroy();
}

VkImage VulkanTexture::handle() const noexcept {
	return this->image;
}

VkImageView VulkanTexture::view(bool cutout) const noexcept {
	return cutout && this->cutoutView ? this->cutoutView : this->imageView;
}

#ifdef NORTHREND_GPU_PROFILING
double VulkanTexture::image_creation_time() const noexcept {
	return this->imageCreationTime;
}
#endif

VkFormat VulkanTexture::vulkan_format(const TextureFormat format) noexcept {
	switch (format) {
	case TextureFormat::bc1Srgb:
		return VK_FORMAT_BC1_RGBA_SRGB_BLOCK;
	case TextureFormat::bc2Srgb:
		return VK_FORMAT_BC2_SRGB_BLOCK;
	case TextureFormat::bc3Srgb:
		return VK_FORMAT_BC3_SRGB_BLOCK;
	case TextureFormat::r8Unorm:
		return VK_FORMAT_R8_UNORM;
	case TextureFormat::bgra8Srgb:
		return VK_FORMAT_B8G8R8A8_SRGB;
	case TextureFormat::rgba8Unorm:
		return VK_FORMAT_R8G8B8A8_UNORM;
	}

	return VK_FORMAT_UNDEFINED;
}

void VulkanTexture::destroy() noexcept {
	if (this->cutoutView != VK_NULL_HANDLE) {
		vkDestroyImageView(this->device.handle(), this->cutoutView, nullptr);
		this->cutoutView = VK_NULL_HANDLE;
	}

	if (this->imageView != VK_NULL_HANDLE) {
		vkDestroyImageView(this->device.handle(), this->imageView, nullptr);
		this->imageView = VK_NULL_HANDLE;
	}

	if (this->image != VK_NULL_HANDLE) {
		vkDestroyImage(this->device.handle(), this->image, nullptr);
		this->image = VK_NULL_HANDLE;
	}

	if (this->allocation) {
		this->allocator.release(this->allocation);
		this->allocation = {};
	}
}

}
