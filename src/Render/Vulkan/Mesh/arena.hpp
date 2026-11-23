#pragma once

#include "Render/Vulkan/Transfer/segment.hpp"
#include "Render/Vulkan/Mesh/allocation.hpp"

#include <volk.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace Northrend {

class VulkanDevice;
class VulkanMeshPage;

class VulkanMeshArena final {
public:
	explicit VulkanMeshArena(VulkanDevice& device) noexcept;
	~VulkanMeshArena();

	VulkanMeshArena(const VulkanMeshArena&) = delete;
	VulkanMeshArena& operator=(const VulkanMeshArena&) = delete;

	[[nodiscard]] VulkanMeshAllocation allocate(VkDeviceSize size);
	struct SharedAllocation {
		VulkanMeshAllocation vertices;
		VkDeviceSize indexOffset;
	};
	[[nodiscard]] std::optional<SharedAllocation> allocate_with_shared_indices(VkDeviceSize vertexSize,
		VkDeviceSize indexSize, std::span<const VulkanTransferSegment> indices);
	void release(const VulkanMeshAllocation& allocation) noexcept;
	void upload(const VulkanMeshAllocation& allocation, VkDeviceSize size,
		std::span<const VulkanTransferSegment> segments);

	[[nodiscard]] VkBuffer buffer(std::size_t page) const noexcept;
	[[nodiscard]] std::size_t page_count() const noexcept;
	[[nodiscard]] std::uint64_t revision() const noexcept;

private:
	static constexpr VkDeviceSize Alignment = 32;
	static constexpr VkDeviceSize PageCapacity = 128ULL * 1024ULL * 1024ULL;

	[[nodiscard]] static VkDeviceSize aligned(VkDeviceSize size);
	[[nodiscard]] VulkanMeshAllocation allocate_page(VkDeviceSize size);

	VulkanDevice& device;
	std::vector<std::unique_ptr<VulkanMeshPage>> pages;
	std::vector<std::byte> sharedIndexBytes;
	std::uint64_t currentRevision = 0;
};

}
