#pragma once

#include "Math/matrix.hpp"
#include "Render/sections.hpp"
#include "Render/Vulkan/uniform.hpp"

#include <volk.h>

#include <cstddef>
#include <array>
#include <cstdint>

namespace Northrend {

struct RenderFrame;
class VulkanDevice;
class VulkanMaterialStore;

class VulkanMeshPipeline final {
public:
	VulkanMeshPipeline(VulkanDevice& device, const VulkanMaterialStore& materials, VkRenderPass renderPass,
		VkExtent2D extent, VkSurfaceTransformFlagBitsKHR transform, std::size_t imageCount, bool displayBlend);
	~VulkanMeshPipeline();

	VulkanMeshPipeline(const VulkanMeshPipeline&) = delete;
	VulkanMeshPipeline& operator=(const VulkanMeshPipeline&) = delete;

	[[nodiscard]] const Matrix4& update_frame(std::size_t imageIndex, const RenderFrame& frame);
	void bind_frame(VkCommandBuffer commandBuffer, std::size_t imageIndex) const noexcept;
	void bind_world(VkCommandBuffer commandBuffer, TerrainShading shading) const noexcept;
	void bind_transformed(VkCommandBuffer commandBuffer, std::uint32_t blendMode, bool doubleSided,
		bool impostor = false, bool effects = false) const noexcept;
	void set_double_sided(VkCommandBuffer commandBuffer, bool doubleSided) const noexcept;
	[[nodiscard]] bool dynamic_culling() const noexcept;
	[[nodiscard]] VkPipelineLayout pipeline_layout() const noexcept;

private:
	[[nodiscard]] VkPipeline create_graphics_pipeline(VkRenderPass renderPass, VkExtent2D extent,
		VkShaderModule vertexShader, VkShaderModule fragmentShader, bool transformed, std::uint32_t blendMode = 0,
		bool doubleSided = false, TerrainShading shading = TerrainShading::layered, bool effects = false) const;

	void create_layout();
	void destroy() noexcept;

	VulkanDevice& device;
	const VulkanMaterialStore& materials;
	VulkanFrameUniform frameUniform;
	VkPipelineLayout layout = VK_NULL_HANDLE;
	VkPipeline impostorPipeline = VK_NULL_HANDLE;
	std::array<VkPipeline, 3> worldPipelines {};
	static constexpr std::size_t BlendModeCount = 12;
	static constexpr std::size_t TransformedPipelineCount = BlendModeCount * 2;

	std::array<VkPipeline, TransformedPipelineCount * 2> transformedPipelines {};
};

}
