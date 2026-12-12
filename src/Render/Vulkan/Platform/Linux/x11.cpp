#include "Render/Vulkan/Platform/Linux/x11.hpp"

#include "Render/Vulkan/result.hpp"

namespace Northrend::VulkanPlatform {

VkSurfaceKHR create_x11_surface(VkInstance instance, const X11WindowHandle& handle) {
	const VkXlibSurfaceCreateInfoKHR createInfo {
		.sType = VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR,
		.pNext = nullptr,
		.flags = 0,
		.dpy = static_cast<Display*>(handle.display),
		.window = static_cast<::Window>(handle.window)
	};

	VkSurfaceKHR surface = VK_NULL_HANDLE;
	check_vulkan(vkCreateXlibSurfaceKHR(instance, &createInfo, nullptr, &surface),
		"Failed to create Vulkan X11 surface");

	return surface;
}

}
