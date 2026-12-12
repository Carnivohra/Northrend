#include "Render/Vulkan/Transfer/page.hpp"

namespace Northrend {

VulkanTransferPage::VulkanTransferPage(VulkanDevice& device, const VkDeviceSize capacity) :
	buffer(device, capacity, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
		VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT),
	freeRanges(0, capacity) {
	static_cast<void>(this->buffer.map());
}

std::optional<VkDeviceSize> VulkanTransferPage::allocate(const VkDeviceSize size) {
	return this->freeRanges.allocate(size);
}

void VulkanTransferPage::release(const VkDeviceSize offset, const VkDeviceSize size) noexcept {
	if (size == 0 || offset >= this->buffer.size() || size > this->buffer.size() - offset) {
		return;
	}

	this->freeRanges.release(offset, size);
}

void VulkanTransferPage::write(const std::span<const std::byte> data, const VkDeviceSize offset) {
	this->buffer.write(data, offset);
}

VkBuffer VulkanTransferPage::handle() const noexcept {
	return this->buffer.handle();
}

}
