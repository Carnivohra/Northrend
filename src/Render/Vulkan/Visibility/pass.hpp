#pragma once

#include "Math/matrix.hpp"
#include "Render/camera.hpp"

#include <volk.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace Northrend {

struct RenderFrame;
class VulkanBuffer;
class VulkanDepthPyramid;
class VulkanDevice;

class VulkanVisibilityPass final {
public:
	VulkanVisibilityPass(VulkanDevice& device, const VulkanDepthPyramid& depthPyramid, std::size_t imageCount);
	~VulkanVisibilityPass();

	VulkanVisibilityPass(const VulkanVisibilityPass&) = delete;
	VulkanVisibilityPass& operator=(const VulkanVisibilityPass&) = delete;

	void collect(std::size_t imageIndex, const RenderFrame& frame);
	void prepare(std::size_t imageIndex, const RenderFrame& frame, const Matrix4& viewProjection);
	[[nodiscard]] bool dispatches(std::size_t imageIndex) const noexcept;
	void record(VkCommandBuffer commandBuffer, std::size_t imageIndex) const noexcept;
	void submitted(std::size_t imageIndex, std::uint64_t serial) noexcept;

	[[nodiscard]] std::span<const std::uint8_t> instance_visibility() const noexcept;
	[[nodiscard]] std::uint64_t visibility_revision() const noexcept;

private:
	struct Settings final {
		Matrix4 viewProjection;
		std::uint32_t width;
		std::uint32_t height;
		std::uint32_t mipCount;
		std::uint32_t clusterCount;
	};

	struct Bounds final {
		float minimum[4];
		float maximum[4];
	};

	struct Slot final {
		std::unique_ptr<VulkanBuffer> settings;
		std::unique_ptr<VulkanBuffer> bounds;
		std::unique_ptr<VulkanBuffer> visibility;
		Settings* mappedSettings = nullptr;
		Bounds* mappedBounds = nullptr;
		std::uint32_t* mappedVisibility = nullptr;
		VkDescriptorSet descriptor = VK_NULL_HANDLE;
		std::size_t capacity = 0;
		std::uint32_t clusterCount = 0;
		std::uint64_t clusterRevision = 0;
		std::uint64_t boundsRevision = 0;
		std::uint64_t instanceRevision = 0;
		std::uint64_t submissionSerial = 0;
		Camera camera;
		bool pending = false;
	};

	[[nodiscard]] static std::size_t buffer_capacity(std::size_t required) noexcept;
	[[nodiscard]] static bool camera_compatible(const Camera& submitted, const Camera& current) noexcept;
	void create_layout();
	void create_sampler();
	void create_slots(const VulkanDepthPyramid& depthPyramid, std::size_t imageCount);
	void resize_slot(Slot& slot, std::size_t required);
	void update_descriptor(Slot& slot, VkImageView depthView);
	void apply_occlusion(const Slot& slot, const RenderFrame& frame);
	void reset_visibility(std::size_t instanceCount, std::uint64_t clusterRevision);
	void destroy() noexcept;

	VulkanDevice& device;
	const VulkanDepthPyramid& depthPyramid;
	VkDescriptorSetLayout descriptorLayout = VK_NULL_HANDLE;
	VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
	VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
	VkPipeline pipeline = VK_NULL_HANDLE;
	VkSampler sampler = VK_NULL_HANDLE;
	std::vector<Slot> slots;
	std::vector<std::uint8_t> instanceVisibility;
	std::vector<std::uint8_t> pendingVisibility;
	std::vector<std::uint8_t> occlusionHistory;
	std::vector<std::uint16_t> membershipCounts;
	std::vector<std::uint16_t> occludedMemberships;
	std::uint64_t membershipRevision = 0;
	std::uint64_t visibilityRevision = 1;
	std::uint64_t lastCollectedSerial = 0;
	static constexpr std::chrono::milliseconds ProbeInterval {64};
	std::chrono::steady_clock::time_point nextProbe {};
	Camera occlusionCamera;
	std::uint64_t occlusionInstanceRevision = 0;
	bool hasOcclusionHistory = false;
};

}
