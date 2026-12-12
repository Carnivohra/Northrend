#pragma once

#include <volk.h>

#include <optional>
#include <vector>

namespace Northrend {

// Sorted, disjoint, half-open byte ranges within one Vulkan allocation.
class VulkanFreeRanges final {
public:
	VulkanFreeRanges() = default;
	VulkanFreeRanges(VkDeviceSize begin, VkDeviceSize end);

	[[nodiscard]] std::optional<VkDeviceSize> allocate(VkDeviceSize size, VkDeviceSize alignment = 1);
	void release(VkDeviceSize offset, VkDeviceSize size) noexcept;

private:
	struct Range {
		VkDeviceSize begin, end;
	};

	std::vector<Range> ranges;
};

}
