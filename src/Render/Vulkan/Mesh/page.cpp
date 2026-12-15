#include "Render/Vulkan/Mesh/page.hpp"

namespace Northrend {

VulkanMeshPage::VulkanMeshPage(VulkanDevice& device, const VkDeviceSize capacity) :
	buffer(device, capacity,
		VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
			VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
		VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
	freeRanges(0, capacity) {}

std::optional<VkDeviceSize> VulkanMeshPage::allocate(const VkDeviceSize size) noexcept {
	return this->freeRanges.allocate(size);
}

void VulkanMeshPage::release(const VkDeviceSize offset, const VkDeviceSize size) noexcept {
	if (size == 0 || offset >= this->buffer.size() || size > this->buffer.size() - offset) {
		return;
	}

	this->freeRanges.release(offset, size);
}

VkBuffer VulkanMeshPage::handle() const noexcept {
	return this->buffer.handle();
}

}
