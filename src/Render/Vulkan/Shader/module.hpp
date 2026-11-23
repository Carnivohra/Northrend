#pragma once

#include <volk.h>

#include <span>

namespace Northrend {

class VulkanShaderModule final {
public:
	VulkanShaderModule(VkDevice device, std::span<const unsigned char> code);
	~VulkanShaderModule();
	VulkanShaderModule(const VulkanShaderModule&) = delete;
	VulkanShaderModule& operator=(const VulkanShaderModule&) = delete;

	[[nodiscard]] VkShaderModule handle() const noexcept {
		return module;
	}

private:
	VkDevice device;
	VkShaderModule module = VK_NULL_HANDLE;
};

[[nodiscard]] VkPipeline create_compute_pipeline(VkDevice device, VkPipelineLayout layout,
	std::span<const unsigned char> code);

}
