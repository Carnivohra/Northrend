#include "Render/Vulkan/commands.hpp"

#include "Render/Vulkan/result.hpp"
#include "Render/Vulkan/Mesh/store.hpp"
#include "Render/Vulkan/Material/store.hpp"
#include "Render/Vulkan/Depth/pyramid.hpp"
#include "Render/Vulkan/target.hpp"
#include "Render/Vulkan/Visibility/pass.hpp"
#include "Render/Vulkan/device.hpp"
#include "Render/Vulkan/Mesh/pipeline.hpp"
#include "Render/frame.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>

namespace Northrend {

namespace {

void begin_recording(const VkCommandBuffer commandBuffer, const VkCommandBufferInheritanceInfo* inheritance = nullptr) {
	check_vulkan(vkResetCommandBuffer(commandBuffer, 0), "Failed to reset a Vulkan command buffer");

	const VkCommandBufferBeginInfo beginInfo {
		.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
		.pNext = nullptr,
		.flags = inheritance ? VkCommandBufferUsageFlags {VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT} : 0U,
		.pInheritanceInfo = inheritance
	};
	check_vulkan(vkBeginCommandBuffer(commandBuffer, &beginInfo), "Failed to begin a Vulkan command buffer");
}

void finish_recording(const VkCommandBuffer commandBuffer) {
	check_vulkan(vkEndCommandBuffer(commandBuffer), "Failed to record a Vulkan command buffer");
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
	check_vulkan(vkCreateCommandPool(this->device.handle(), &createInfo, nullptr, &this->pool),
		"Failed to create the Vulkan command pool");
}

VulkanCommandContext::~VulkanCommandContext() {
	this->release();

	if (this->pool != VK_NULL_HANDLE) {
		vkDestroyCommandPool(this->device.handle(), this->pool, nullptr);
	}
}

void VulkanCommandContext::allocate(std::size_t count) {
	this->release();
	std::vector<VkCommandBuffer> allocated(3 * count);
	const VkCommandBufferAllocateInfo allocateInfo {
		.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
		.pNext = nullptr,
		.commandPool = this->pool,
		.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
		.commandBufferCount = static_cast<std::uint32_t>(allocated.size())
	};
	check_vulkan(vkAllocateCommandBuffers(this->device.handle(), &allocateInfo, allocated.data()),
		"Failed to allocate Vulkan command buffers");

	this->buffers = std::move(allocated);
	allocated.resize(PassCount * count);
	auto secondaryInfo = allocateInfo;
	secondaryInfo.level = VK_COMMAND_BUFFER_LEVEL_SECONDARY;
	secondaryInfo.commandBufferCount = static_cast<std::uint32_t>(allocated.size());

	if (vkAllocateCommandBuffers(this->device.handle(), &secondaryInfo, allocated.data()) != VK_SUCCESS) {
		throw std::runtime_error("Failed to allocate secondary graphics command buffers");
	}

	this->secondary = std::move(allocated);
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

	if (!this->secondary.empty()) {
		vkFreeCommandBuffers(this->device.handle(), this->pool, static_cast<std::uint32_t>(this->secondary.size()),
			this->secondary.data());
		this->secondary.clear();
	}
}

VkCommandBuffer VulkanCommandContext::record_vertices(std::size_t imageIndex, VulkanMeshStore& meshes) {
	if (!meshes.vertices_pending()) {
		return VK_NULL_HANDLE;
	}

	const auto command = this->buffers[2 * this->recordings.size() + imageIndex];
	begin_recording(command);
	meshes.record_vertices(command);
	finish_recording(command);
	return command;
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

	const bool first = !recording.graphics;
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

	const auto passes = std::span(this->secondary).subspan(imageIndex * PassCount, PassCount);
	const VkCommandBufferInheritanceInfo inheritance {
		.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO,
		.pNext = nullptr,
		.renderPass = target.render_pass(),
		.subpass = 0,
		.framebuffer = target.framebuffer(imageIndex),
		.occlusionQueryEnable = VK_FALSE,
		.queryFlags = 0,
		.pipelineStatistics = 0
	};
	const bool groupsChanged = first || recording.groups != this->batch.group_version();
	const auto recordPass = [&](Pass pass, bool changed, auto draw) {
		if (!changed) {
			return;
		}

		const auto cmd = passes[static_cast<std::size_t>(pass)];
		begin_recording(cmd, &inheritance);
		pipeline.bind_frame(cmd, imageIndex);
		draw(cmd);
		finish_recording(cmd);
	};
	recordPass(Pass::terrain, first || recording.world != this->batch.world_version(), [&](auto cmd) {
		this->batch.draw_world(cmd, imageIndex, meshes, materials, pipeline);
#ifdef NORTHREND_GPU_PROFILING
		this->timer.mark(cmd, imageIndex, VulkanGpuTimer::Boundary::afterTerrain);
#endif
	});
	recordPass(Pass::opaque, groupsChanged, [&](auto cmd) {
#if defined(NORTHREND_GPU_PROFILING)
		const auto opaque = std::span(renderFrame.groups.opaque);
		const auto split = std::ranges::lower_bound(opaque, 2U, {}, &InstancedSection::pipelineKey);
#ifndef NORTHREND_BENCHMARK_DISABLE_WMO
		this->batch.draw_doodads(cmd, imageIndex, meshes, materials, pipeline, {opaque.begin(), split});
#endif
		this->timer.mark(cmd, imageIndex, VulkanGpuTimer::Boundary::afterOpaque);
#ifndef NORTHREND_BENCHMARK_DISABLE_WMO
		this->batch.draw_doodads(cmd, imageIndex, meshes, materials, pipeline, {split, opaque.end()});
#endif
		this->timer.mark(cmd, imageIndex, VulkanGpuTimer::Boundary::afterAlphaTest);
#elif !defined(NORTHREND_BENCHMARK_DISABLE_WMO)
		this->batch.draw_doodads(cmd, imageIndex, meshes, materials, pipeline, renderFrame.groups.opaque);
#endif
	});
	recordPass(Pass::wmo, first || recording.visible != this->batch.visible_version(), [&](auto cmd) {
#ifndef NORTHREND_BENCHMARK_DISABLE_WMO
		this->batch.draw_wmo(cmd, imageIndex, meshes, materials, pipeline);
#endif
#ifdef NORTHREND_GPU_PROFILING
		this->timer.mark(cmd, imageIndex, VulkanGpuTimer::Boundary::afterWmo);
#endif
	});
	recordPass(Pass::blended, groupsChanged, [&](auto cmd) {
#ifndef NORTHREND_BENCHMARK_DISABLE_WMO
		this->batch.draw_doodads(cmd, imageIndex, meshes, materials, pipeline, renderFrame.groups.blended);
#endif
#ifdef NORTHREND_GPU_PROFILING
		this->timer.mark(cmd, imageIndex, VulkanGpuTimer::Boundary::afterBlended);
#endif
	});
#if defined(NORTHREND_GPU_PROFILING) && !defined(NORTHREND_BENCHMARK_DISABLE_WMO)
	this->batch.log_doodads(meshes, renderFrame.groups);
#endif
	recording.world = this->batch.world_version();
	recording.visible = this->batch.visible_version();
	recording.groups = this->batch.group_version();
	vkCmdBeginRenderPass(commandBuffer, &renderPassInfo, VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS);
	vkCmdExecuteCommands(commandBuffer, static_cast<std::uint32_t>(passes.size()), passes.data());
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
