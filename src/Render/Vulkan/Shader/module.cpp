#include "Render/Vulkan/Shader/module.hpp"

#include <cstdint>
#include <stdexcept>
#include <string>

namespace Northrend {

VulkanShaderModule::VulkanShaderModule(VkDevice device, std::span<const unsigned char> code) : device(device) {
	if (code.empty() || code.size() % sizeof(std::uint32_t) != 0) {
		throw std::runtime_error("Vulkan shader bytecode is invalid");
	}

	const VkShaderModuleCreateInfo createInfo {
		.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
		.pNext = nullptr,
		.flags = 0,
		.codeSize = code.size(),
		.pCode = reinterpret_cast<const std::uint32_t*>(code.data())
	};
	const VkResult result = vkCreateShaderModule(device, &createInfo, nullptr, &this->module);

	if (result != VK_SUCCESS) {
		throw std::runtime_error("Failed to create a Vulkan shader module: " + std::to_string(result));
	}
}

VulkanShaderModule::~VulkanShaderModule() {
	vkDestroyShaderModule(device, module, nullptr);
}

VkPipeline create_compute_pipeline(VkDevice device, VkPipelineLayout layout, std::span<const unsigned char> code) {
	const VulkanShaderModule shader(device, code);
	const VkPipelineShaderStageCreateInfo stage {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
		.pNext = nullptr,
		.flags = 0,
		.stage = VK_SHADER_STAGE_COMPUTE_BIT,
		.module = shader.handle(),
		.pName = "main",
		.pSpecializationInfo = nullptr
	};
	const VkComputePipelineCreateInfo createInfo {
		.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
		.pNext = nullptr,
		.flags = 0,
		.stage = stage,
		.layout = layout,
		.basePipelineHandle = VK_NULL_HANDLE,
		.basePipelineIndex = -1
	};
	VkPipeline pipeline = VK_NULL_HANDLE;
	const VkResult result = vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &createInfo, nullptr, &pipeline);
	if (result != VK_SUCCESS) {
		throw std::runtime_error("Failed to create a Vulkan compute pipeline: " + std::to_string(result));
	}
	return pipeline;
}

}
