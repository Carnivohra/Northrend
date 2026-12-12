#include "Render/Vulkan/Platform/Surface/creation.hpp"
#include "Render/Vulkan/Platform/Surface/extension.hpp"

#include "Render/Vulkan/result.hpp"

namespace Northrend::VulkanPlatform {

const char* surface_extension(const NativeWindowHandle&) {
	return VK_KHR_WIN32_SURFACE_EXTENSION_NAME;
}

VkSurfaceKHR create_surface(VkInstance instance, const NativeWindowHandle& handle) {
	const VkWin32SurfaceCreateInfoKHR createInfo {
		.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR,
		.pNext = nullptr,
		.flags = 0,
		.hinstance = static_cast<HINSTANCE>(handle.instance),
		.hwnd = static_cast<HWND>(handle.window)
	};

	VkSurfaceKHR surface = VK_NULL_HANDLE;
	check_vulkan(vkCreateWin32SurfaceKHR(instance, &createInfo, nullptr, &surface),
		"Failed to create Vulkan Win32 surface");

	return surface;
}

}
