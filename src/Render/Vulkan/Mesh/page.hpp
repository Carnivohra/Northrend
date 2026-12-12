#pragma once

#include "Render/Vulkan/buffer.hpp"
#include "Render/Vulkan/ranges.hpp"

#include <cstddef>
#include <optional>

namespace Northrend {

class VulkanDevice;

class VulkanMeshPage final {
public:
	VulkanMeshPage(VulkanDevice& device, VkDeviceSize capacity);

	VulkanMeshPage(const VulkanMeshPage&) = delete;
	VulkanMeshPage& operator=(const VulkanMeshPage&) = delete;

	[[nodiscard]] std::optional<VkDeviceSize> allocate(VkDeviceSize size) noexcept;
	void release(VkDeviceSize offset, VkDeviceSize size) noexcept;

	// Immutable for the lifetime of this page, independent of individual mesh allocations.
	std::optional<VkDeviceSize> sharedIndices;
	[[nodiscard]] VkBuffer handle() const noexcept;

private:
	VulkanBuffer buffer;
	VulkanFreeRanges freeRanges;
};

}
