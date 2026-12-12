#include "Render/Vulkan/ranges.hpp"

#include <algorithm>
#include <iterator>

namespace Northrend {

VulkanFreeRanges::VulkanFreeRanges(VkDeviceSize begin, VkDeviceSize end) {
	if (begin < end) {
		this->ranges.push_back({begin, end});
	}
}

std::optional<VkDeviceSize> VulkanFreeRanges::allocate(VkDeviceSize size, VkDeviceSize alignment) {
	for (auto it = this->ranges.begin(); it != this->ranges.end(); ++it) {
		const VkDeviceSize available = it->end - it->begin;
		const VkDeviceSize remainder = alignment == 1 ? 0 : it->begin % alignment;
		const VkDeviceSize padding = remainder == 0 ? 0 : alignment - remainder;

		if (size > available || padding > available - size) {
			continue;
		}

		const VkDeviceSize begin = it->begin + padding;
		const VkDeviceSize end = begin + size;

		if (padding != 0) {
			if (end < it->end) {
				// Insert before changing the prefix so a failed allocation leaves the range intact.
				it = std::prev(this->ranges.insert(std::next(it), {end, it->end}));
			}

			it->end = begin;
		} else if (end < it->end) {
			it->begin = end;
		} else {
			this->ranges.erase(it);
		}

		return begin;
	}

	return std::nullopt;
}

void VulkanFreeRanges::release(VkDeviceSize offset, VkDeviceSize size) noexcept {
	const VkDeviceSize end = offset + size;
	const auto first = std::ranges::lower_bound(this->ranges, offset, {}, &Range::end);

	if (first == this->ranges.end() || first->begin > end) {
		try {
			this->ranges.insert(first, {offset, end});
		} catch (...) {
			// A destructor can leave a range reserved if bookkeeping runs out of memory.
		}

		return;
	}

	const auto next = std::next(first);
	const auto last = std::upper_bound(next, this->ranges.end(), end,
		[](VkDeviceSize value, const Range& range) { return value < range.begin; });
	first->begin = std::min(first->begin, offset);
	first->end = std::max(std::prev(last)->end, end);
	this->ranges.erase(next, last);
}

}
