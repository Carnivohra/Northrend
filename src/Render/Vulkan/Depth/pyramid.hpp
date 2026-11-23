#pragma once

#include <volk.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace Northrend {

class VulkanDevice;

class VulkanDepthPyramid final {
public:
	VulkanDepthPyramid(VulkanDevice& device, VkExtent2D extent, std::span<const VkImageView> depthViews);
	~VulkanDepthPyramid();

	VulkanDepthPyramid(const VulkanDepthPyramid&) = delete;
	VulkanDepthPyramid& operator=(const VulkanDepthPyramid&) = delete;

	void record(VkCommandBuffer commandBuffer, std::size_t imageIndex) const noexcept;
	[[nodiscard]] VkImageView view(std::size_t imageIndex) const noexcept;
	[[nodiscard]] VkExtent2D extent() const noexcept;
	[[nodiscard]] std::uint32_t mip_count() const noexcept;

private:
	struct Image {
		VkImage handle = VK_NULL_HANDLE;
		VkDeviceMemory memory = VK_NULL_HANDLE;
		VkImageView view = VK_NULL_HANDLE;
		std::vector<VkImageView> views;
	};

	void create_layout();
	void create_sampler();
	void create_images(std::size_t imageCount);
	void initialize_images();
	void create_descriptors(std::span<const VkImageView> depthViews);
	void destroy() noexcept;

	VulkanDevice& device;
	VkExtent2D sourceExtent;
	VkExtent2D pyramidExtent;
	std::uint32_t mipCount = 0;
	VkDescriptorSetLayout descriptorLayout = VK_NULL_HANDLE;
	VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
	VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
	VkPipeline pipeline = VK_NULL_HANDLE;
	VkSampler sampler = VK_NULL_HANDLE;
	std::vector<Image> images;
	std::vector<VkDescriptorSet> descriptors;
};

}
