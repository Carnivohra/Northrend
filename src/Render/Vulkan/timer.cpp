#include "Render/Vulkan/timer.hpp"

#include "Render/Vulkan/result.hpp"
#include "Render/Vulkan/device.hpp"

#include <array>
#include <limits>
#include <stdexcept>

namespace Northrend {

VulkanGpuTimer::VulkanGpuTimer(VulkanDevice& device) : device(device) {
	VkPhysicalDeviceProperties deviceProperties;
	vkGetPhysicalDeviceProperties(this->device.physical(), &deviceProperties);

	std::uint32_t familyCount = 0;
	vkGetPhysicalDeviceQueueFamilyProperties(this->device.physical(), &familyCount, nullptr);
	std::vector<VkQueueFamilyProperties> familyProperties(familyCount);
	vkGetPhysicalDeviceQueueFamilyProperties(this->device.physical(), &familyCount, familyProperties.data());

	const std::uint32_t family = this->device.graphics_family();

	if (family >= familyProperties.size() || familyProperties[family].timestampValidBits == 0) {
		return;
	}

	const std::uint32_t validBits = familyProperties[family].timestampValidBits;
	this->timestampPeriod = deviceProperties.limits.timestampPeriod;
	this->timestampMask = validBits >= 64 ? std::numeric_limits<std::uint64_t>::max() : (1ULL << validBits) - 1ULL;
}

VulkanGpuTimer::~VulkanGpuTimer() {
	this->release();
}

void VulkanGpuTimer::allocate(const std::size_t count) {
	this->release();

	if (this->timestampMask == 0 || count == 0) {
		return;
	}

	if (count > std::numeric_limits<std::uint32_t>::max() / QueryCount) {
		throw std::overflow_error("Vulkan GPU timer exceeds the query index range");
	}

	const VkQueryPoolCreateInfo createInfo {
		.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
		.pNext = nullptr,
		.flags = 0,
		.queryType = VK_QUERY_TYPE_TIMESTAMP,
		.queryCount = static_cast<std::uint32_t>(count * QueryCount),
		.pipelineStatistics = 0
	};
	check_vulkan(vkCreateQueryPool(this->device.handle(), &createInfo, nullptr, &this->pool),
		"Failed to create the Vulkan GPU timer");

	this->pending.assign(count, false);
	this->timing.reset();

	for (auto& pass : this->passTimings) {
		pass.reset();
	}
}

void VulkanGpuTimer::release() noexcept {
	this->pending.clear();
	this->timing.reset();

	for (auto& pass : this->passTimings) {
		pass.reset();
	}

	if (this->pool != VK_NULL_HANDLE) {
		vkDestroyQueryPool(this->device.handle(), this->pool, nullptr);
		this->pool = VK_NULL_HANDLE;
	}
}

void VulkanGpuTimer::begin(const VkCommandBuffer commandBuffer, const std::size_t imageIndex) const noexcept {
	if (this->pool == VK_NULL_HANDLE) {
		return;
	}

	const std::uint32_t firstQuery = this->first_query(imageIndex);
	vkCmdResetQueryPool(commandBuffer, this->pool, firstQuery, QueryCount);
	vkCmdWriteTimestamp(commandBuffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, this->pool, firstQuery);
}

void VulkanGpuTimer::end(const VkCommandBuffer commandBuffer, const std::size_t imageIndex) const noexcept {
	this->mark(commandBuffer, imageIndex, Boundary::frameEnd);
}

void VulkanGpuTimer::mark(const VkCommandBuffer commandBuffer, const std::size_t imageIndex,
	const Boundary boundary) const noexcept {
	if (this->pool == VK_NULL_HANDLE) {
		return;
	}

	vkCmdWriteTimestamp(commandBuffer, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, this->pool,
		this->first_query(imageIndex) + static_cast<std::uint32_t>(boundary));
}

void VulkanGpuTimer::submitted(const std::size_t imageIndex) noexcept {
	if (this->pool != VK_NULL_HANDLE) {
		this->pending[imageIndex] = true;
	}
}

std::optional<Timing::Summary> VulkanGpuTimer::collect(const std::size_t imageIndex) {
	if (this->pool == VK_NULL_HANDLE || !this->pending[imageIndex]) {
		return std::nullopt;
	}

	std::array<std::uint64_t, QueryCount> timestamps {};
	const VkResult result = vkGetQueryPoolResults(this->device.handle(), this->pool, this->first_query(imageIndex),
		static_cast<std::uint32_t>(timestamps.size()), sizeof(timestamps), timestamps.data(), sizeof(std::uint64_t),
		VK_QUERY_RESULT_64_BIT);

	if (result == VK_NOT_READY) {
		return std::nullopt;
	}

	check_vulkan(result, "Failed to read the Vulkan GPU timer");

	this->pending[imageIndex] = false;
	const auto elapsed = [&](std::size_t first, std::size_t last) {
		return static_cast<double>((timestamps[last] - timestamps[first]) & this->timestampMask) *
			this->timestampPeriod / 1'000'000.0;
	};
	// One interval per consecutive pair of boundaries, in command submission order.
	constexpr std::array names {
		"GPU terrain", "GPU M2 opaque", "GPU M2 alpha test", "GPU WMO", "GPU M2 blended", "GPU frame tail"
	};
	static_assert(names.size() == QueryCount - 1);

	for (std::size_t i = 0; i < names.size(); ++i) {
		if (const auto summary = this->passTimings[i].record(elapsed(i, i + 1))) {
			Timing::write(names[i], *summary);
		}
	}

	return this->timing.record(elapsed(0, QueryCount - 1));
}

std::uint32_t VulkanGpuTimer::first_query(const std::size_t imageIndex) const noexcept {
	return static_cast<std::uint32_t>(imageIndex * QueryCount);
}

}
