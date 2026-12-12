#pragma once

#include <volk.h>

#include <stdexcept>
#include <string>

namespace Northrend {

inline void check_vulkan(VkResult result, const char* message) {
	if (result != VK_SUCCESS) {
		throw std::runtime_error(std::string(message) + ": " + std::to_string(result));
	}
}

}
