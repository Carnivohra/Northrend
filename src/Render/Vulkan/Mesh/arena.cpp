#include "Render/Vulkan/Mesh/arena.hpp"

#include "Render/Vulkan/device.hpp"
#include "Render/Vulkan/Mesh/page.hpp"
#include "Render/Vulkan/Transfer/segment.hpp"

#include <algorithm>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace Northrend {

VulkanMeshArena::VulkanMeshArena(VulkanDevice& device) noexcept : device(device) {}

VulkanMeshArena::~VulkanMeshArena() = default;

VulkanMeshAllocation VulkanMeshArena::allocate(const VkDeviceSize size) {
	const VkDeviceSize allocationSize = aligned(size);

	for (std::size_t page = 0; page < this->pages.size(); ++page) {
		const std::optional<VkDeviceSize> offset = this->pages[page]->allocate(allocationSize);

		if (!offset) {
			continue;
		}

		return VulkanMeshAllocation {.page = page, .offset = *offset, .size = allocationSize};
	}

	return this->allocate_page(allocationSize);
}

std::optional<VulkanMeshArena::SharedAllocation>
VulkanMeshArena::allocate_with_shared_indices(const VkDeviceSize vertexSize, const VkDeviceSize indexSize,
	const std::span<const VulkanTransferSegment> indices) {
	if (indexSize == 0 || indexSize > PageCapacity / 64 || vertexSize > PageCapacity - aligned(indexSize)) {
		return std::nullopt;
	}

	if (!this->sharedIndexBytes.empty() && this->sharedIndexBytes.size() != indexSize) {
		return std::nullopt;
	}

	VkDeviceSize end = 0;

	for (const auto& segment : indices) {
		if (segment.offset != end || segment.data.size() > indexSize - end) {
			throw std::invalid_argument("Shared mesh indices must form a contiguous range");
		}

		end += segment.data.size();

		if (!this->sharedIndexBytes.empty() &&
			std::memcmp(this->sharedIndexBytes.data() + segment.offset, segment.data.data(), segment.data.size()) !=
				0) {
			return std::nullopt;
		}
	}

	if (end != indexSize) {
		throw std::invalid_argument("Shared mesh index size does not match its ranges");
	}

	if (this->sharedIndexBytes.empty()) {
		this->sharedIndexBytes.reserve(indexSize);

		for (const auto& segment : indices) {
			this->sharedIndexBytes.insert(this->sharedIndexBytes.end(), segment.data.begin(), segment.data.end());
		}
	}

	const auto vertices = this->allocate(vertexSize);
	auto& page = *this->pages[vertices.page];

	if (page.sharedIndices) {
		return SharedAllocation {vertices, *page.sharedIndices};
	}

	const auto capacity = aligned(indexSize);
	const auto offset = page.allocate(capacity);

	if (!offset) {
		this->release(vertices);
		return std::nullopt;
	}

	try {
		const VulkanTransferSegment segment {this->sharedIndexBytes, 0};
		this->device.upload_buffer(page.handle(), *offset, indexSize, std::span(&segment, 1));
	} catch (...) {
		page.release(*offset, capacity);
		this->release(vertices);
		throw;
	}

	page.sharedIndices = offset;
	return SharedAllocation {vertices, *offset};
}

void VulkanMeshArena::release(const VulkanMeshAllocation& allocation) noexcept {
	if (allocation.page >= this->pages.size()) {
		return;
	}

	this->pages[allocation.page]->release(allocation.offset, allocation.size);
}

void VulkanMeshArena::upload(const VulkanMeshAllocation& allocation, const VkDeviceSize size,
	const std::span<const VulkanTransferSegment> segments) {
	if (allocation.page >= this->pages.size() || size > allocation.size) {
		throw std::out_of_range("Vulkan mesh arena upload exceeds its allocation");
	}

	this->device.upload_buffer(this->pages[allocation.page]->handle(), allocation.offset, size, segments);
}

VkBuffer VulkanMeshArena::buffer(const std::size_t page) const noexcept {
	return page < this->pages.size() ? this->pages[page]->handle() : VK_NULL_HANDLE;
}

std::size_t VulkanMeshArena::page_count() const noexcept {
	return this->pages.size();
}

std::uint64_t VulkanMeshArena::revision() const noexcept {
	return this->currentRevision;
}

VkDeviceSize VulkanMeshArena::aligned(const VkDeviceSize size) {
	if (size == 0) {
		throw std::invalid_argument("Vulkan mesh allocation size must be positive");
	}

	if (size > std::numeric_limits<VkDeviceSize>::max() - (Alignment - 1)) {
		throw std::overflow_error("Vulkan mesh allocation size overflow");
	}

	const VkDeviceSize remainder = size % Alignment;
	return remainder == 0 ? size : size + Alignment - remainder;
}

VulkanMeshAllocation VulkanMeshArena::allocate_page(const VkDeviceSize size) {
	const VkDeviceSize capacity = std::max(PageCapacity, size);
	const std::size_t page = this->pages.size();
	auto added = std::make_unique<VulkanMeshPage>(this->device, capacity);
	const std::optional<VkDeviceSize> offset = added->allocate(size);

	if (!offset) {
		throw std::runtime_error("Failed to allocate from a new Vulkan mesh page");
	}

	this->pages.push_back(std::move(added));
	++this->currentRevision;
	return VulkanMeshAllocation {.page = page, .offset = *offset, .size = size};
}

}
