#include "Render/Vulkan/Platform/Surface/creation.hpp"

#include "Render/Vulkan/result.hpp"

#include <android/native_window.h>

namespace Northrend::VulkanPlatform {

VkSurfaceKHR create_surface(VkInstance instance, const NativeWindowHandle& handle) {
	const VkAndroidSurfaceCreateInfoKHR createInfo {
		.sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR,
		.pNext = nullptr,
		.flags = 0,
		.window = static_cast<ANativeWindow*>(handle.window)
	};

	VkSurfaceKHR surface = VK_NULL_HANDLE;
	check_vulkan(vkCreateAndroidSurfaceKHR(instance, &createInfo, nullptr, &surface),
		"Failed to create Vulkan Android surface");

	return surface;
}

}
