#pragma once

#include <volk.h>

#include <cstddef>
#include <limits>

namespace Northrend {

struct VulkanTextureAllocation final {
	static constexpr std::size_t InvalidBlock = std::numeric_limits<std::size_t>::max();

	std::size_t block = InvalidBlock;
	VkDeviceSize offset = 0;
	VkDeviceSize size = 0;

	[[nodiscard]] explicit operator bool() const noexcept {
		return this->block != InvalidBlock;
	}
};

}
