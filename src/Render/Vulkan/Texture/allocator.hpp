#pragma once

#include "Render/Vulkan/Texture/allocation.hpp"

#include <volk.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace Northrend {

class VulkanDevice;

class VulkanTextureAllocator final {
public:
	explicit VulkanTextureAllocator(VulkanDevice& device) noexcept;
	~VulkanTextureAllocator();

	VulkanTextureAllocator(const VulkanTextureAllocator&) = delete;
	VulkanTextureAllocator& operator=(const VulkanTextureAllocator&) = delete;

	[[nodiscard]] VulkanTextureAllocation allocate(const VkMemoryRequirements& requirements, VkImage image,
		bool dedicated);
	void release(const VulkanTextureAllocation& allocation) noexcept;
	[[nodiscard]] VkDeviceMemory memory(const VulkanTextureAllocation& allocation) const noexcept;

#ifdef NORTHREND_GPU_PROFILING
	[[nodiscard]] VkDeviceSize used_bytes() const noexcept;
	[[nodiscard]] VkDeviceSize committed_bytes() const noexcept;
	[[nodiscard]] VkDeviceSize peak_committed_bytes() const noexcept;
	[[nodiscard]] std::uint64_t block_allocations() const noexcept;
	[[nodiscard]] double allocation_milliseconds() const noexcept;
	void reset_metrics() noexcept;
#endif

private:
	struct Range final {
		VkDeviceSize offset;
		VkDeviceSize size;
	};

	struct Block final {
		VkDeviceMemory memory = VK_NULL_HANDLE;
		VkDeviceSize capacity = 0;
		VkDeviceSize used = 0;
		std::uint32_t memoryType = 0;
		bool dedicated = false;
		std::vector<Range> freeRanges;
	};

	static constexpr VkDeviceSize BlockCapacity = 64ULL * 1024ULL * 1024ULL;

	[[nodiscard]] static VkDeviceSize aligned(VkDeviceSize offset, VkDeviceSize alignment);
	[[nodiscard]] static bool allocate(Block& block, VkDeviceSize size, VkDeviceSize alignment, VkDeviceSize& offset);
	static void merge(Block& block) noexcept;
	[[nodiscard]] VulkanTextureAllocation allocate_block(std::uint32_t memoryType, VkDeviceSize size,
		VkDeviceSize alignment, VkImage image, bool dedicated);
	[[nodiscard]] std::size_t store(std::unique_ptr<Block> block);

	VulkanDevice& device;
	std::vector<std::unique_ptr<Block>> blocks;
#ifdef NORTHREND_GPU_PROFILING
	VkDeviceSize usedBytes = 0;
	VkDeviceSize committedBytes = 0;
	VkDeviceSize peakCommittedBytes = 0;
	std::uint64_t newBlockAllocations = 0;
	double allocationMilliseconds = 0.0;
#endif
};

}
