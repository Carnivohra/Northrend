#pragma once

#include "Render/Texture/format.hpp"
#include "Render/Vulkan/Texture/allocation.hpp"

#include <volk.h>

#include <cstddef>
#include <cstdint>

namespace Northrend {

class VulkanDevice;
class VulkanTextureAllocator;

class VulkanTexture final {
public:
	VulkanTexture(VulkanDevice& device, VulkanTextureAllocator& allocator, TextureFormat format, std::uint32_t width,
		std::uint32_t height, std::uint32_t layers, std::size_t mipCount, bool array, std::size_t cutoutMipCount,
		VkImageUsageFlags usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
	~VulkanTexture();

	VulkanTexture(const VulkanTexture&) = delete;
	VulkanTexture& operator=(const VulkanTexture&) = delete;

	[[nodiscard]] VkImage handle() const noexcept;
	[[nodiscard]] VkImageView view(bool cutout = false) const noexcept;
#ifdef NORTHREND_GPU_PROFILING
	[[nodiscard]] double image_creation_time() const noexcept;
#endif

private:
	[[nodiscard]] static VkFormat vulkan_format(TextureFormat format) noexcept;
	void destroy() noexcept;

	VulkanDevice& device;
	VulkanTextureAllocator& allocator;
	VulkanTextureAllocation allocation;
	VkImage image = VK_NULL_HANDLE;
	VkImageView imageView = VK_NULL_HANDLE;
	VkImageView cutoutView = VK_NULL_HANDLE;
#ifdef NORTHREND_GPU_PROFILING
	double imageCreationTime = 0.0;
#endif
};

}
