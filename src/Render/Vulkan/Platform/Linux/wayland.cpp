#include "Render/Vulkan/Platform/Linux/wayland.hpp"

#include "Render/Vulkan/result.hpp"

namespace Northrend::VulkanPlatform {

VkSurfaceKHR create_wayland_surface(VkInstance instance, const WaylandWindowHandle& handle) {
	const VkWaylandSurfaceCreateInfoKHR createInfo {
		.sType = VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR,
		.pNext = nullptr,
		.flags = 0,
		.display = static_cast<wl_display*>(handle.display),
		.surface = static_cast<wl_surface*>(handle.surface)
	};

	VkSurfaceKHR surface = VK_NULL_HANDLE;
	check_vulkan(vkCreateWaylandSurfaceKHR(instance, &createInfo, nullptr, &surface),
		"Failed to create Vulkan Wayland surface");

	return surface;
}

}
