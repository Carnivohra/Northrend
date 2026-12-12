#include "Render/Vulkan/Texture/allocator.hpp"

#include "Render/Vulkan/result.hpp"
#include "Render/Vulkan/device.hpp"

#ifdef NORTHREND_GPU_PROFILING
#include <chrono>
#endif

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace Northrend {

VulkanTextureAllocator::VulkanTextureAllocator(VulkanDevice& device) noexcept : device(device) {}

VulkanTextureAllocator::~VulkanTextureAllocator() = default;

VulkanTextureAllocator::Block::~Block() {
	if (this->memory != VK_NULL_HANDLE) {
		vkFreeMemory(this->device, this->memory, nullptr);
	}
}

VulkanTextureAllocation VulkanTextureAllocator::allocate(const VkMemoryRequirements& requirements, const VkImage image,
	const bool dedicated) {
	if (requirements.size == 0 || requirements.alignment == 0 || requirements.memoryTypeBits == 0) {
		throw std::invalid_argument("Vulkan texture memory requirements are invalid");
	}

	const std::uint32_t memoryType = this->device.memory_type(requirements.memoryTypeBits,
		VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

	if (!dedicated) {
		for (std::size_t index = 0; index < this->blocks.size(); ++index) {
			Block* block = this->blocks[index].get();

			if (!block || block->dedicated || block->memoryType != memoryType) {
				continue;
			}

			const auto offset = block->freeRanges.allocate(requirements.size, requirements.alignment);

			if (!offset) {
				continue;
			}

			block->used += requirements.size;
#ifdef NORTHREND_GPU_PROFILING
			this->usedBytes += requirements.size;
#endif
			return VulkanTextureAllocation {.block = index, .offset = *offset, .size = requirements.size};
		}
	}

	return this->allocate_block(memoryType, requirements.size, requirements.alignment, image, dedicated);
}

void VulkanTextureAllocator::release(const VulkanTextureAllocation& allocation) noexcept {
	if (!allocation || allocation.block >= this->blocks.size()) {
		return;
	}

	Block* block = this->blocks[allocation.block].get();

	if (!block || allocation.size == 0 || allocation.offset >= block->capacity ||
		allocation.size > block->capacity - allocation.offset || allocation.size > block->used) {
		return;
	}

#ifdef NORTHREND_GPU_PROFILING
	this->usedBytes -= allocation.size;
#endif
	block->used -= allocation.size;

	if (block->dedicated) {
#ifdef NORTHREND_GPU_PROFILING
		this->committedBytes -= block->capacity;
#endif
		this->blocks[allocation.block].reset();
		return;
	}

	block->freeRanges.release(allocation.offset, allocation.size);
}

VkDeviceMemory VulkanTextureAllocator::memory(const VulkanTextureAllocation& allocation) const noexcept {
	if (!allocation || allocation.block >= this->blocks.size() || !this->blocks[allocation.block]) {
		return VK_NULL_HANDLE;
	}

	return this->blocks[allocation.block]->memory;
}

#ifdef NORTHREND_GPU_PROFILING
VkDeviceSize VulkanTextureAllocator::used_bytes() const noexcept {
	return this->usedBytes;
}

VkDeviceSize VulkanTextureAllocator::committed_bytes() const noexcept {
	return this->committedBytes;
}

VkDeviceSize VulkanTextureAllocator::peak_committed_bytes() const noexcept {
	return this->peakCommittedBytes;
}

std::uint64_t VulkanTextureAllocator::block_allocations() const noexcept {
	return this->newBlockAllocations;
}

double VulkanTextureAllocator::allocation_milliseconds() const noexcept {
	return this->allocationMilliseconds;
}

void VulkanTextureAllocator::reset_metrics() noexcept {
	this->newBlockAllocations = 0;
	this->allocationMilliseconds = 0.0;
}
#endif

VkDeviceSize VulkanTextureAllocator::aligned(const VkDeviceSize offset, const VkDeviceSize alignment) {
	const VkDeviceSize remainder = offset % alignment;

	if (remainder == 0) {
		return offset;
	}

	const VkDeviceSize padding = alignment - remainder;

	if (offset > std::numeric_limits<VkDeviceSize>::max() - padding) {
		throw std::overflow_error("Vulkan texture allocation alignment overflow");
	}

	return offset + padding;
}

VulkanTextureAllocation VulkanTextureAllocator::allocate_block(const std::uint32_t memoryType, const VkDeviceSize size,
	const VkDeviceSize alignment, const VkImage image, const bool dedicated) {
	const VkDeviceSize minimumCapacity = aligned(size, alignment);
	VkDeviceSize capacity = dedicated ? minimumCapacity : std::max(BlockCapacity, minimumCapacity);
	auto block = std::make_unique<Block>(this->device.handle());
	block->capacity = capacity;
	block->memoryType = memoryType;
	block->dedicated = dedicated;
	VkMemoryDedicatedAllocateInfo dedicatedInfo {
		.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
		.pNext = nullptr,
		.image = image,
		.buffer = VK_NULL_HANDLE
	};
	VkMemoryAllocateInfo allocateInfo {
		.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
		.pNext = dedicated ? &dedicatedInfo : nullptr,
		.allocationSize = capacity,
		.memoryTypeIndex = memoryType
	};
#ifdef NORTHREND_GPU_PROFILING
	const auto allocationStart = std::chrono::steady_clock::now();
#endif
	VkDeviceMemory memory = VK_NULL_HANDLE;
	VkResult result = vkAllocateMemory(this->device.handle(), &allocateInfo, nullptr, &memory);

	if (result != VK_SUCCESS && !dedicated && capacity != minimumCapacity) {
		capacity = minimumCapacity;
		block->capacity = capacity;
		allocateInfo.allocationSize = capacity;
		result = vkAllocateMemory(this->device.handle(), &allocateInfo, nullptr, &memory);
	}

#ifdef NORTHREND_GPU_PROFILING
	this->allocationMilliseconds +=
		std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - allocationStart).count();
#endif

	check_vulkan(result, "Failed to allocate Vulkan texture memory");
	block->memory = memory;
	block->used = size;

	if (!dedicated && size < capacity) {
		block->freeRanges = VulkanFreeRanges(size, capacity);
	}

	const std::size_t index = this->store(std::move(block));
#ifdef NORTHREND_GPU_PROFILING
	this->usedBytes += size;
	this->committedBytes += capacity;
	this->peakCommittedBytes = std::max(this->peakCommittedBytes, this->committedBytes);
	++this->newBlockAllocations;
#endif
	return VulkanTextureAllocation {.block = index, .offset = 0, .size = size};
}

std::size_t VulkanTextureAllocator::store(std::unique_ptr<Block> block) {
	const auto available = std::ranges::find_if(this->blocks,
		[](const auto& candidate) { return candidate == nullptr; });

	if (available != this->blocks.end()) {
		const std::size_t index = static_cast<std::size_t>(available - this->blocks.begin());
		*available = std::move(block);
		return index;
	}

	const std::size_t index = this->blocks.size();
	this->blocks.push_back(std::move(block));
	return index;
}

}
