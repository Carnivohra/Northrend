#pragma once

#include "Render/Mesh/skin.hpp"
#include "Render/Vulkan/Mesh/allocation.hpp"
#include "Math/matrix.hpp"

#include <volk.h>

#include <array>
#include <memory>
#include <vector>

namespace Northrend {

class VulkanMeshArena;

class VulkanMeshSkin final {
public:
	VulkanMeshSkin(VulkanMeshArena& arena, VkDeviceSize size, std::size_t boneCount);
	~VulkanMeshSkin();
	VulkanMeshSkin(const VulkanMeshSkin&) = delete;
	VulkanMeshSkin& operator=(const VulkanMeshSkin&) = delete;

private:
	friend class VulkanSkinning;

	VulkanMeshArena& arena;
	VulkanMeshAllocation allocation;
	std::array<VkDescriptorSet, 2> sets {};
	struct Dispatch {
		std::uint32_t source, destination, bones, vertexCount;
	} dispatch {};
	std::vector<Matrix4> pose;
	std::size_t boneCount = 0;
	bool queued = false;
};

class VulkanSkinning final {
public:
	VulkanSkinning(VkDevice device, VkPhysicalDevice physical);
	~VulkanSkinning();
	VulkanSkinning(const VulkanSkinning&) = delete;
	VulkanSkinning& operator=(const VulkanSkinning&) = delete;

	[[nodiscard]] std::unique_ptr<VulkanMeshSkin> bind(VulkanMeshArena& arena, const VulkanMeshAllocation& target,
		const MeshSkin& skin);
	void update(VulkanMeshSkin& skin, std::span<const Matrix4> bones);
	void cancel(VulkanMeshSkin& skin) noexcept;
	[[nodiscard]] bool pending() const noexcept {
		return !poses.empty();
	}
	void record(VkCommandBuffer command);

private:
	struct Page {
		VkDescriptorPool pool = VK_NULL_HANDLE;
		VkDescriptorSet set = VK_NULL_HANDLE;
	};

	VkDescriptorSet descriptor(const VulkanMeshArena& arena, std::size_t page);
	void destroy() noexcept;

	VkDevice device;
	VkDeviceSize maximumRange;
	std::uint32_t maximumGroups;
	VkDescriptorSetLayout descriptorLayout = VK_NULL_HANDLE;
	VkPipelineLayout layout = VK_NULL_HANDLE;
	VkPipeline pipeline = VK_NULL_HANDLE;
	std::vector<Page> pages;
	std::vector<VulkanMeshSkin*> poses;
};

}
