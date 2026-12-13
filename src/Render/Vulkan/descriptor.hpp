#pragma once

#include <volk.h>

#include <cstdint>

namespace Northrend {

[[nodiscard]] inline VkWriteDescriptorSet image_descriptor_write(VkDescriptorSet set, std::uint32_t binding,
	VkDescriptorType type, const VkDescriptorImageInfo* images, std::uint32_t count = 1) noexcept {
	VkWriteDescriptorSet write {};
	write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
	write.dstSet = set;
	write.dstBinding = binding;
	write.descriptorType = type;
	write.descriptorCount = count;
	write.pImageInfo = images;
	return write;
}

[[nodiscard]] inline VkWriteDescriptorSet buffer_descriptor_write(VkDescriptorSet set, std::uint32_t binding,
	VkDescriptorType type, const VkDescriptorBufferInfo& buffer) noexcept {
	VkWriteDescriptorSet write {};
	write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
	write.dstSet = set;
	write.dstBinding = binding;
	write.descriptorType = type;
	write.descriptorCount = 1;
	write.pBufferInfo = &buffer;
	return write;
}

}
