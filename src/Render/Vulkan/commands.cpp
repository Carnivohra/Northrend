#include "Render/Vulkan/commands.hpp"

#include "Render/Vulkan/Mesh/store.hpp"
#include "Render/Vulkan/Material/store.hpp"
#include "Render/Vulkan/Depth/pyramid.hpp"
#include "Render/Vulkan/target.hpp"
#include "Render/Vulkan/Visibility/pass.hpp"
#include "Render/Vulkan/device.hpp"
#include "Render/Vulkan/Mesh/pipeline.hpp"
#include "Render/frame.hpp"

#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace Northrend {

namespace {

void begin_recording(const VkCommandBuffer commandBuffer) {
	VkResult result = vkResetCommandBuffer(commandBuffer, 0);

	if (result != VK_SUCCESS) {
		throw std::runtime_error("Failed to reset a Vulkan command buffer: " + std::to_string(result));
	}

	const VkCommandBufferBeginInfo beginInfo {
		.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
		.pNext = nullptr,
		.flags = 0,
		.pInheritanceInfo = nullptr
	};
	result = vkBeginCommandBuffer(commandBuffer, &beginInfo);

	if (result != VK_SUCCESS) {
		throw std::runtime_error("Failed to begin a Vulkan command buffer: " + std::to_string(result));
	}
}

void finish_recording(const VkCommandBuffer commandBuffer) {
	const VkResult result = vkEndCommandBuffer(commandBuffer);

	if (result != VK_SUCCESS) {
		throw std::runtime_error("Failed to record a Vulkan command buffer: " + std::to_string(result));
	}
}

}

VulkanCommandContext::VulkanCommandContext(VulkanDevice& device) :
	device(device), batch(device)
#ifdef NORTHREND_GPU_PROFILING
	,
	timer(device)
#endif
{
	const VkCommandPoolCreateInfo createInfo {
		.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
		.pNext = nullptr,
		.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
		.queueFamilyIndex = this->device.graphics_family()
	};
	const VkResult result = vkCreateCommandPool(this->device.handle(), &createInfo, nullptr, &this->pool);

	if (result != VK_SUCCESS) {
		throw std::runtime_error("Failed to create the Vulkan command pool: " + std::to_string(result));
	}
}

VulkanCommandContext::~VulkanCommandContext() {
	this->release();

	if (this->pool != VK_NULL_HANDLE) {
		vkDestroyCommandPool(this->device.handle(), this->pool, nullptr);
	}
}

void VulkanCommandContext::allocate(std::size_t count) {
	this->release();
	std::vector<VkCommandBuffer> allocated(2 * count);
	const VkCommandBufferAllocateInfo allocateInfo {
		.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
		.pNext = nullptr,
		.commandPool = this->pool,
		.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
		.commandBufferCount = static_cast<std::uint32_t>(allocated.size())
	};
	const VkResult result = vkAllocateCommandBuffers(this->device.handle(), &allocateInfo, allocated.data());

	if (result != VK_SUCCESS) {
		throw std::runtime_error("Failed to allocate Vulkan command buffers: " + std::to_string(result));
	}

	this->buffers = std::move(allocated);
	this->recordings.assign(count, {});
	this->batch.allocate(count);

#ifdef NORTHREND_GPU_PROFILING
	this->timer.allocate(count);
#endif
}

void VulkanCommandContext::release() noexcept {
	this->batch.release();

#ifdef NORTHREND_GPU_PROFILING
	this->timer.release();
#endif

	this->recordings.clear();

	if (this->buffers.empty()) {
		return;
	}

	vkFreeCommandBuffers(this->device.handle(), this->pool, static_cast<std::uint32_t>(this->buffers.size()),
		this->buffers.data());
	this->buffers.clear();
}

void VulkanCommandContext::record(std::size_t imageIndex, const RenderFrame& renderFrame,
	const VulkanRenderTarget& target, const VulkanVisibilityPass& visibility, VulkanMeshPipeline& pipeline,
	const VulkanMeshStore& meshes, const VulkanMaterialStore& materials, const VkClearColorValue& clearColor) {
	auto& recording = this->recordings[imageIndex];
	const bool changed = this->batch.update(imageIndex, renderFrame, meshes, materials,
		visibility.instance_visibility(), visibility.visibility_revision());

	if (recording.graphics && !changed) {
		return;
	}

	recording.graphics = false;
	const VkCommandBuffer commandBuffer = this->buffers[imageIndex];
	begin_recording(commandBuffer);

#ifdef NORTHREND_GPU_PROFILING
	this->timer.begin(commandBuffer, imageIndex);
#endif

	std::array<VkClearValue, 2> clearValues {};
	clearValues[0].color = clearColor;
	clearValues[1].depthStencil = VkClearDepthStencilValue {.depth = 0.0F, .stencil = 0};
	const VkRenderPassBeginInfo renderPassInfo {
		.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
		.pNext = nullptr,
		.renderPass = target.render_pass(),
		.framebuffer = target.framebuffer(imageIndex),
		.renderArea = VkRect2D {.offset = VkOffset2D {.x = 0, .y = 0}, .extent = target.extent()},
		.clearValueCount = static_cast<std::uint32_t>(clearValues.size()),
		.pClearValues = clearValues.data()
	};

	vkCmdBeginRenderPass(commandBuffer, &renderPassInfo, VK_SUBPASS_CONTENTS_INLINE);
	pipeline.bind_frame(commandBuffer, imageIndex);
	this->batch.draw_world(commandBuffer, imageIndex, meshes, materials, pipeline);

#ifndef NORTHREND_BENCHMARK_DISABLE_WMO
	this->batch.draw_transformed(commandBuffer, imageIndex, meshes, materials, pipeline, renderFrame.groups);
#endif

	vkCmdEndRenderPass(commandBuffer);
	finish_recording(commandBuffer);
	recording.graphics = true;
}

VkCommandBuffer VulkanCommandContext::record_visibility(const std::size_t imageIndex, const RenderFrame& frame,
	[[maybe_unused]] const VulkanDepthPyramid& depthPyramid, [[maybe_unused]] const VulkanVisibilityPass& visibility) {

#if defined(NORTHREND_BENCHMARK_DISABLE_HZB)
	constexpr bool dispatch = false;
#elif defined(NORTHREND_BENCHMARK_DISABLE_OCCLUSION)
	constexpr bool dispatch = true;
#else
	const bool dispatch = visibility.dispatches(imageIndex);
#endif
#ifndef NORTHREND_GPU_PROFILING
	if (!dispatch) {
		return VK_NULL_HANDLE;
	}
#endif

	auto& recording = this->recordings[imageIndex];
	const VkCommandBuffer commandBuffer = this->buffers[this->recordings.size() + imageIndex];

	if (recording.dispatch == dispatch && (!dispatch || recording.clusterRevision == frame.clustersRevision)) {
		return commandBuffer;
	}

	recording.dispatch.reset();
	begin_recording(commandBuffer);

	if (dispatch) {
		depthPyramid.record(commandBuffer, imageIndex);
#ifndef NORTHREND_BENCHMARK_DISABLE_OCCLUSION
		visibility.record(commandBuffer, imageIndex);
#endif
	}
#ifdef NORTHREND_GPU_PROFILING
	this->timer.end(commandBuffer, imageIndex);
#endif

	finish_recording(commandBuffer);
	recording.dispatch = dispatch;
	recording.clusterRevision = frame.clustersRevision;
	return commandBuffer;
}

#ifdef NORTHREND_GPU_PROFILING
void VulkanCommandContext::submitted(const std::size_t imageIndex) noexcept {
	this->timer.submitted(imageIndex);
}
#endif

VkCommandBuffer VulkanCommandContext::handle(std::size_t imageIndex) const noexcept {
	return this->buffers[imageIndex];
}

#ifdef NORTHREND_GPU_PROFILING
std::optional<Timing::Summary> VulkanCommandContext::gpu_time(const std::size_t imageIndex) {
	return this->timer.collect(imageIndex);
}
#endif

}
