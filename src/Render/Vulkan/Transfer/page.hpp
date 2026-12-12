#pragma once

#include "Render/Vulkan/buffer.hpp"
#include "Render/Vulkan/ranges.hpp"

#include <cstddef>
#include <optional>
#include <span>

namespace Northrend {

class VulkanDevice;

class VulkanTransferPage final {
public:
	VulkanTransferPage(VulkanDevice& device, VkDeviceSize capacity);

	VulkanTransferPage(const VulkanTransferPage&) = delete;
	VulkanTransferPage& operator=(const VulkanTransferPage&) = delete;

	[[nodiscard]] std::optional<VkDeviceSize> allocate(VkDeviceSize size);
	void release(VkDeviceSize offset, VkDeviceSize size) noexcept;
	void write(std::span<const std::byte> data, VkDeviceSize offset);
	[[nodiscard]] VkBuffer handle() const noexcept;

private:
	VulkanBuffer buffer;
	VulkanFreeRanges freeRanges;
};

}
