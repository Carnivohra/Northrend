#include "Render/Vulkan/Mesh/pipeline.hpp"

#include "Render/Vulkan/result.hpp"
#include "Render/Vulkan/Shader/Mesh/fragment.hpp"
#include "Render/Vulkan/Shader/Mesh/effects-vertex.hpp"
#include "Render/Vulkan/Shader/Mesh/effects-fragment.hpp"
#include "Render/Vulkan/Shader/Mesh/impostor-fragment.hpp"
#include "Render/Vulkan/Shader/Mesh/impostor-vertex.hpp"
#include "Render/Vulkan/Shader/Mesh/terrain.hpp"
#include "Render/Vulkan/Shader/Mesh/vertex.hpp"
#include "Render/Vulkan/Shader/Mesh/world.hpp"
#include "Render/Vulkan/Shader/module.hpp"
#include "Render/Mesh/vertex.hpp"
#include "Render/Vulkan/device.hpp"
#include "Render/Vulkan/Material/store.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace Northrend {

namespace {

constexpr VkVertexInputAttributeDescription attribute(std::uint32_t location, VkFormat format, std::uint32_t offset,
	std::uint32_t binding = 0) {
	return VkVertexInputAttributeDescription {
		.location = location,
		.binding = binding,
		.format = format,
		.offset = offset
	};
}

}

VulkanMeshPipeline::VulkanMeshPipeline(VulkanDevice& device, const VulkanMaterialStore& materials,
	VkRenderPass renderPass, VkExtent2D extent, VkSurfaceTransformFlagBitsKHR transform, std::size_t imageCount,
	bool displayBlend) :
	device(device), materials(materials), frameUniform(device, extent, transform, imageCount, displayBlend) {
	try {
		this->create_layout();
		const VulkanShaderModule worldVertex(device.handle(), VulkanShader::MeshWorldVertex);
		const VulkanShaderModule terrainFragment(device.handle(), VulkanShader::MeshTerrainFragment);
		const VulkanShaderModule effectsVertex(device.handle(), VulkanShader::MeshEffectsVertex);
		const VulkanShaderModule effectsFragment(device.handle(), VulkanShader::MeshEffectsFragment);
		const VulkanShaderModule meshVertex(device.handle(), VulkanShader::MeshVertex);
		const VulkanShaderModule meshFragment(device.handle(), VulkanShader::MeshFragment);
		const VulkanShaderModule impostorVertex(device.handle(), VulkanShader::ImpostorVertex);
		const VulkanShaderModule impostorFragment(device.handle(), VulkanShader::ImpostorFragment);
		impostorPipeline = create_graphics_pipeline(renderPass, extent, impostorVertex.handle(),
			impostorFragment.handle(), true, 1, true);

		for (std::size_t i = 0; i < worldPipelines.size(); ++i) {
			worldPipelines[i] = create_graphics_pipeline(renderPass, extent, worldVertex.handle(),
				terrainFragment.handle(), false, 0, false, static_cast<TerrainShading>(i));
		}

		const std::size_t pipelineCount = this->dynamic_culling() ? BlendModeCount : TransformedPipelineCount;

		for (std::size_t pipeline = 0; pipeline < pipelineCount; ++pipeline) {
			const std::uint32_t blendMode = static_cast<std::uint32_t>(pipeline % BlendModeCount);
			const bool doubleSided = pipeline >= BlendModeCount;
			this->transformedPipelines[pipeline] = this->create_graphics_pipeline(renderPass, extent,
				meshVertex.handle(), meshFragment.handle(), true, blendMode, doubleSided);
			transformedPipelines[pipeline + TransformedPipelineCount] = create_graphics_pipeline(renderPass, extent,
				effectsVertex.handle(), effectsFragment.handle(), true, blendMode, doubleSided, TerrainShading::layered,
				true);
		}
	} catch (...) {
		this->destroy();
		throw;
	}
}

VulkanMeshPipeline::~VulkanMeshPipeline() {
	this->destroy();
}

const Matrix4& VulkanMeshPipeline::update_frame(std::size_t imageIndex, const RenderFrame& frame) {
	return this->frameUniform.update(imageIndex, frame);
}

void VulkanMeshPipeline::bind_world(const VkCommandBuffer commandBuffer, TerrainShading shading) const noexcept {
	vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
		worldPipelines[static_cast<std::size_t>(shading)]);
}

void VulkanMeshPipeline::bind_transformed(const VkCommandBuffer commandBuffer, const std::uint32_t blendMode,
	const bool doubleSided, bool impostor, bool effects) const noexcept {
	const std::size_t index = std::min<std::size_t>(blendMode, BlendModeCount - 1) +
		(!this->dynamic_culling() && doubleSided ? BlendModeCount : 0);
	vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
		impostor ? impostorPipeline : this->transformedPipelines[index + (effects ? TransformedPipelineCount : 0)]);

	if (this->dynamic_culling()) {
		this->set_double_sided(commandBuffer, doubleSided);
	}
}

void VulkanMeshPipeline::set_double_sided(const VkCommandBuffer commandBuffer, const bool doubleSided) const noexcept {
	vkCmdSetCullMode(commandBuffer, doubleSided ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT);
}

bool VulkanMeshPipeline::dynamic_culling() const noexcept {
	return this->device.extended_dynamic_state();
}

VkPipelineLayout VulkanMeshPipeline::pipeline_layout() const noexcept {
	return this->layout;
}

void VulkanMeshPipeline::bind_frame(const VkCommandBuffer commandBuffer, const std::size_t imageIndex) const noexcept {
	this->frameUniform.bind(commandBuffer, this->layout, imageIndex);
}

void VulkanMeshPipeline::create_layout() {
	const VkDescriptorSetLayout descriptorLayouts[] {
		this->frameUniform.descriptor_layout(), this->materials.descriptor_layout()
	};
	static_assert(offsetof(MaterialProperties, shader) == 0 && offsetof(MaterialProperties, flags) == 8 &&
		offsetof(MaterialProperties, textureCount) == 12 && offsetof(MaterialProperties, indexedTextures) == 16 &&
		sizeof(MaterialProperties) == 32);
	const VkPushConstantRange materialRange {
		.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
		.offset = 0,
		.size = sizeof(MaterialProperties)
	};
	const VkPipelineLayoutCreateInfo createInfo {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
		.pNext = nullptr,
		.flags = 0,
		.setLayoutCount = 2,
		.pSetLayouts = descriptorLayouts,
		.pushConstantRangeCount = 1,
		.pPushConstantRanges = &materialRange
	};
	check_vulkan(vkCreatePipelineLayout(this->device.handle(), &createInfo, nullptr, &this->layout),
		"Failed to create the Vulkan pipeline layout");
}

VkPipeline VulkanMeshPipeline::create_graphics_pipeline(const VkRenderPass renderPass, const VkExtent2D extent,
	VkShaderModule vertexShader, VkShaderModule fragmentShader, const bool transformed, const std::uint32_t blendMode,
	const bool doubleSided, TerrainShading shading, bool effects) const {
	const std::uint32_t mode = transformed ? blendMode : static_cast<std::uint32_t>(shading);
	const VkSpecializationMapEntry modeEntry {.constantID = 0, .offset = 0, .size = sizeof(blendMode)};
	const VkSpecializationInfo
		fragmentSettings {.mapEntryCount = 1, .pMapEntries = &modeEntry, .dataSize = sizeof(blendMode), .pData = &mode};
	const VkPipelineShaderStageCreateInfo shaderStages[] {
		VkPipelineShaderStageCreateInfo {
			.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
			.pNext = nullptr,
			.flags = 0,
			.stage = VK_SHADER_STAGE_VERTEX_BIT,
			.module = vertexShader,
			.pName = "main",
			.pSpecializationInfo = nullptr
		},
		VkPipelineShaderStageCreateInfo {
			.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
			.pNext = nullptr,
			.flags = 0,
			.stage = VK_SHADER_STAGE_FRAGMENT_BIT,
			.module = fragmentShader,
			.pName = "main",
			.pSpecializationInfo = &fragmentSettings
		}
	};
	constexpr VkVertexInputBindingDescription bindings[] {
		{.binding = 0, .stride = sizeof(MeshVertex), .inputRate = VK_VERTEX_INPUT_RATE_VERTEX},
		{.binding = 1, .stride = sizeof(Matrix4), .inputRate = VK_VERTEX_INPUT_RATE_INSTANCE}
	};
	constexpr auto position = attribute(0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(MeshVertex, position));
	constexpr auto normal = attribute(1, VK_FORMAT_R8G8B8A8_SNORM, offsetof(MeshVertex, normal));
	constexpr auto uv = attribute(2, VK_FORMAT_R32G32_SFLOAT, offsetof(MeshVertex, textureCoordinates));
	const std::array transformedAttributes {
		position, normal, uv, attribute(3, VK_FORMAT_R32G32B32A32_SFLOAT, 0, 1),
		attribute(4, VK_FORMAT_R32G32B32A32_SFLOAT, sizeof(float) * 4, 1),
		attribute(5, VK_FORMAT_R32G32B32A32_SFLOAT, sizeof(float) * 8, 1),
		attribute(6, VK_FORMAT_R32G32B32A32_SFLOAT, sizeof(float) * 12, 1),
		attribute(7, effects ? VK_FORMAT_R32_UINT : VK_FORMAT_R8_UINT, offsetof(MeshVertex, textures)),
		attribute(8, VK_FORMAT_R32_UINT, offsetof(MeshVertex, material))
	};
	constexpr std::array worldAttributes {
		position, normal, uv, attribute(3, VK_FORMAT_R8G8B8A8_UINT, offsetof(MeshVertex, textures)),
		attribute(4, VK_FORMAT_R32_UINT, offsetof(MeshVertex, material))
	};
	using Attributes = std::span<const VkVertexInputAttributeDescription>;
	const auto attributes = transformed ?
		Attributes(transformedAttributes).first(transformedAttributes.size() - !effects) :
		Attributes(worldAttributes);
	const VkPipelineVertexInputStateCreateInfo vertexInput {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
		.pNext = nullptr,
		.flags = 0,
		.vertexBindingDescriptionCount = transformed ? 2U : 1U,
		.pVertexBindingDescriptions = bindings,
		.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(attributes.size()),
		.pVertexAttributeDescriptions = attributes.data()
	};
	const VkPipelineInputAssemblyStateCreateInfo inputAssembly {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
		.pNext = nullptr,
		.flags = 0,
		.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
		.primitiveRestartEnable = VK_FALSE
	};
	const VkViewport viewport {
		.x = 0.0F,
		.y = 0.0F,
		.width = static_cast<float>(extent.width),
		.height = static_cast<float>(extent.height),
		.minDepth = 0.0F,
		.maxDepth = 1.0F
	};
	const VkRect2D scissor {.offset = VkOffset2D {.x = 0, .y = 0}, .extent = extent};
	const VkPipelineViewportStateCreateInfo viewportState {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
		.pNext = nullptr,
		.flags = 0,
		.viewportCount = 1,
		.pViewports = &viewport,
		.scissorCount = 1,
		.pScissors = &scissor
	};
	const VkPipelineRasterizationStateCreateInfo rasterization {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
		.pNext = nullptr,
		.flags = 0,
		.depthClampEnable = VK_FALSE,
		.rasterizerDiscardEnable = VK_FALSE,
		.polygonMode = VK_POLYGON_MODE_FILL,
		.cullMode = transformed && doubleSided ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT,
		.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
		.depthBiasEnable = VK_FALSE,
		.depthBiasConstantFactor = 0.0F,
		.depthBiasClamp = 0.0F,
		.depthBiasSlopeFactor = 0.0F,
		.lineWidth = 1.0F
	};
	const VkDynamicState dynamicStates[] {VK_DYNAMIC_STATE_CULL_MODE};
	const VkPipelineDynamicStateCreateInfo dynamicState {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
		.pNext = nullptr,
		.flags = 0,
		.dynamicStateCount = transformed && this->dynamic_culling() ? 1U : 0U,
		.pDynamicStates = dynamicStates
	};
	const VkPipelineMultisampleStateCreateInfo multisampling {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
		.pNext = nullptr,
		.flags = 0,
		.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
		.sampleShadingEnable = VK_FALSE,
		.minSampleShading = 1.0F,
		.pSampleMask = nullptr,
		.alphaToCoverageEnable = VK_FALSE,
		.alphaToOneEnable = VK_FALSE
	};
	const VkPipelineDepthStencilStateCreateInfo depthStencil {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
		.pNext = nullptr,
		.flags = 0,
		.depthTestEnable = VK_TRUE,
		.depthWriteEnable = blendMode < 2 ? VK_TRUE : VK_FALSE,
		.depthCompareOp = blendMode >= 2 ? VK_COMPARE_OP_GREATER_OR_EQUAL : VK_COMPARE_OP_GREATER,
		.depthBoundsTestEnable = VK_FALSE,
		.stencilTestEnable = VK_FALSE,
		.front = VkStencilOpState {},
		.back = VkStencilOpState {},
		.minDepthBounds = 0.0F,
		.maxDepthBounds = 1.0F
	};
	static constexpr std::array<VkBlendFactor, 12> SourceBlend {
		VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_SRC_ALPHA,
		VK_BLEND_FACTOR_DST_COLOR, VK_BLEND_FACTOR_DST_COLOR, VK_BLEND_FACTOR_DST_COLOR,
		VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_FACTOR_SRC_ALPHA,
		VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_CONSTANT_ALPHA
	};
	static constexpr std::array<VkBlendFactor, 12> DestinationBlend {
		VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_FACTOR_ONE,
		VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_SRC_COLOR, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO,
		VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA
	};
	const std::size_t blendIndex = std::min<std::size_t>(blendMode, SourceBlend.size() - 1);
	const VkPipelineColorBlendAttachmentState colorAttachment {
		.blendEnable = blendMode >= 2 ? VK_TRUE : VK_FALSE,
		.srcColorBlendFactor = SourceBlend[blendIndex],
		.dstColorBlendFactor = DestinationBlend[blendIndex],
		.colorBlendOp = VK_BLEND_OP_ADD,
		.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
		.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO,
		.alphaBlendOp = VK_BLEND_OP_ADD,
		.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
			VK_COLOR_COMPONENT_A_BIT
	};
	const VkPipelineColorBlendStateCreateInfo colorBlending {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
		.pNext = nullptr,
		.flags = 0,
		.logicOpEnable = VK_FALSE,
		.logicOp = VK_LOGIC_OP_COPY,
		.attachmentCount = 1,
		.pAttachments = &colorAttachment,
		.blendConstants = {0.0F, 0.0F, 0.0F, 0.0F}
	};
	const VkGraphicsPipelineCreateInfo createInfo {
		.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
		.pNext = nullptr,
		.flags = 0,
		.stageCount = 2,
		.pStages = shaderStages,
		.pVertexInputState = &vertexInput,
		.pInputAssemblyState = &inputAssembly,
		.pTessellationState = nullptr,
		.pViewportState = &viewportState,
		.pRasterizationState = &rasterization,
		.pMultisampleState = &multisampling,
		.pDepthStencilState = &depthStencil,
		.pColorBlendState = &colorBlending,
		.pDynamicState = transformed && this->dynamic_culling() ? &dynamicState : nullptr,
		.layout = this->layout,
		.renderPass = renderPass,
		.subpass = 0,
		.basePipelineHandle = VK_NULL_HANDLE,
		.basePipelineIndex = -1
	};
	VkPipeline pipeline = VK_NULL_HANDLE;
	check_vulkan(vkCreateGraphicsPipelines(this->device.handle(), VK_NULL_HANDLE, 1, &createInfo, nullptr, &pipeline),
		"Failed to create the Vulkan graphics pipeline");

	return pipeline;
}

void VulkanMeshPipeline::destroy() noexcept {
	if (impostorPipeline) {
		vkDestroyPipeline(device.handle(), impostorPipeline, nullptr);
	}

	for (VkPipeline& pipeline : this->transformedPipelines) {
		if (pipeline != VK_NULL_HANDLE) {
			vkDestroyPipeline(this->device.handle(), pipeline, nullptr);
			pipeline = VK_NULL_HANDLE;
		}
	}

	for (auto& pipeline : worldPipelines) {
		if (pipeline) {
			vkDestroyPipeline(device.handle(), pipeline, nullptr);
			pipeline = VK_NULL_HANDLE;
		}
	}

	if (this->layout != VK_NULL_HANDLE) {
		vkDestroyPipelineLayout(this->device.handle(), this->layout, nullptr);
		this->layout = VK_NULL_HANDLE;
	}
}

}
