#pragma once

#include "Render/Vulkan/Draw/batch.hpp"

#ifdef NORTHREND_GPU_PROFILING
#include "Render/Vulkan/timer.hpp"
#endif

#include <volk.h>

#include <cstddef>
#include <cstdint>
#include <vector>

#include <optional>

namespace Northrend {

struct RenderFrame;
class VulkanDevice;
class VulkanDepthPyramid;
class VulkanMeshStore;
class VulkanMeshPipeline;
class VulkanRenderTarget;
class VulkanMaterialStore;
class VulkanVisibilityPass;

class VulkanCommandContext final {
public:
	explicit VulkanCommandContext(VulkanDevice& device);
	~VulkanCommandContext();

	VulkanCommandContext(const VulkanCommandContext&) = delete;
	VulkanCommandContext& operator=(const VulkanCommandContext&) = delete;

	void allocate(std::size_t count);
	void release() noexcept;

	[[nodiscard]] VkCommandBuffer record_vertices(std::size_t imageIndex, VulkanMeshStore& meshes);
	void record(std::size_t imageIndex, const RenderFrame& frame, const VulkanRenderTarget& target,
		const VulkanVisibilityPass& visibility, VulkanMeshPipeline& pipeline, const VulkanMeshStore& meshes,
		const VulkanMaterialStore& materials, const VkClearColorValue& clearColor);

#ifdef NORTHREND_GPU_PROFILING
	void submitted(std::size_t imageIndex) noexcept;
#endif

	[[nodiscard]] VkCommandBuffer record_visibility(std::size_t imageIndex, const RenderFrame& frame,
		const VulkanDepthPyramid& depthPyramid, const VulkanVisibilityPass& visibility);
	[[nodiscard]] VkCommandBuffer handle(std::size_t imageIndex) const noexcept;

#ifdef NORTHREND_GPU_PROFILING
	[[nodiscard]] std::optional<Timing::Summary> gpu_time(std::size_t imageIndex);
#endif

private:
	VulkanDevice& device;
	VulkanDrawBatch batch;

#ifdef NORTHREND_GPU_PROFILING
	VulkanGpuTimer timer;
#endif

	VkCommandPool pool = VK_NULL_HANDLE;
	std::vector<VkCommandBuffer> buffers;
	enum class Pass : std::size_t { terrain, opaque, wmo, blended, count };
	static constexpr std::size_t PassCount = static_cast<std::size_t>(Pass::count);
	std::vector<VkCommandBuffer> secondary;

	struct Recording {
		std::uint64_t world = 0, visible = 0, groups = 0;
		bool graphics = false;
		std::optional<bool> dispatch;
		std::uint64_t clusterRevision = 0;
	};

	std::vector<Recording> recordings;
};

}
