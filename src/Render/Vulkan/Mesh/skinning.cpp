#include "Render/Vulkan/Mesh/skinning.hpp"

#include "Render/Vulkan/Mesh/arena.hpp"
#include "Render/Vulkan/Shader/Mesh/skin.hpp"
#include "Render/Vulkan/Shader/module.hpp"
#include "Render/Vulkan/descriptor.hpp"
#include "Render/Vulkan/result.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <stdexcept>

namespace Northrend {

VulkanMeshSkin::VulkanMeshSkin(VulkanMeshArena& arena, VkDeviceSize size, std::size_t boneCount) :
	arena(arena), allocation(arena.allocate(size)), boneCount(boneCount) {}

VulkanMeshSkin::~VulkanMeshSkin() {
	arena.release(allocation);
}

VulkanSkinning::VulkanSkinning(VkDevice device, VkPhysicalDevice physical) : device(device) {
	VkPhysicalDeviceProperties properties;
	vkGetPhysicalDeviceProperties(physical, &properties);
	maximumRange = properties.limits.maxStorageBufferRange;
	maximumGroups = properties.limits.maxComputeWorkGroupCount[0];

	try {
		const VkDescriptorSetLayoutBinding binding {
			0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr
		};
		const VkDescriptorSetLayoutCreateInfo descriptors {
			VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 1, &binding
		};
		check_vulkan(vkCreateDescriptorSetLayout(device, &descriptors, nullptr, &descriptorLayout),
			"Failed to create skin descriptor layout");

		const std::array sets {descriptorLayout, descriptorLayout};
		const VkPushConstantRange range {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(VulkanMeshSkin::Dispatch)};
		const VkPipelineLayoutCreateInfo info {
			VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 2, sets.data(), 1, &range
		};
		check_vulkan(vkCreatePipelineLayout(device, &info, nullptr, &layout), "Failed to create skin pipeline layout");
		pipeline = create_compute_pipeline(device, layout, VulkanShader::MeshSkin);
	} catch (...) {
		destroy();
		throw;
	}
}

VulkanSkinning::~VulkanSkinning() {
	destroy();
}

void VulkanSkinning::destroy() noexcept {
	for (const auto& page : pages) {
		vkDestroyDescriptorPool(device, page.pool, nullptr);
	}

	vkDestroyPipeline(device, pipeline, nullptr);
	vkDestroyPipelineLayout(device, layout, nullptr);
	vkDestroyDescriptorSetLayout(device, descriptorLayout, nullptr);
}

VkDescriptorSet VulkanSkinning::descriptor(const VulkanMeshArena& arena, std::size_t index) {
	if (index >= pages.size()) {
		pages.resize(index + 1);
	}

	auto& page = pages[index];

	if (page.set) {
		return page.set;
	}

	const VkDescriptorPoolSize size {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1};
	const VkDescriptorPoolCreateInfo pool {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, 1, 1, &size};

	if (!page.pool) {
		check_vulkan(vkCreateDescriptorPool(device, &pool, nullptr, &page.pool),
			"Failed to create skin descriptor pool");
	}

	const VkDescriptorSetAllocateInfo alloc {
		VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, page.pool, 1, &descriptorLayout
	};
	VkDescriptorSet set;
	check_vulkan(vkAllocateDescriptorSets(device, &alloc, &set), "Failed to allocate skin descriptor set");
	const VkDescriptorBufferInfo buffer {arena.buffer(index), 0, VK_WHOLE_SIZE};
	const auto write = buffer_descriptor_write(set, 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, buffer);
	vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
	page.set = set;
	return set;
}

std::unique_ptr<VulkanMeshSkin> VulkanSkinning::bind(VulkanMeshArena& arena, const VulkanMeshAllocation& target,
	const MeshSkin& skin) {
	const bool indexed = !skin.vertexInfluences.empty();

	if (skin.vertices.size() != (indexed ? skin.vertexInfluences.size() : skin.influences.size())) {
		throw std::invalid_argument("Mesh skin vertex count does not match the influences");
	}

	struct Vertex {
		Vector3 position;
		std::uint32_t normal, weights, bones;
	};
	static_assert(sizeof(Vertex) == 24);
	static_assert(sizeof(MeshVertex) == 32 && offsetof(MeshVertex, normal) == 12);

	const auto count = skin.vertices.size();

	if (!skin.boneCount || skin.boneCount > MeshSkin::MaximumBones || !count || (count - 1) / 64 >= maximumGroups ||
		arena.page_size(target.page) > maximumRange ||
		count > (maximumRange - skin.boneCount * sizeof(Matrix4)) / sizeof(Vertex)) {
		return {};
	}

	std::vector<Vertex> input;
	input.reserve(skin.vertices.size());

	for (std::size_t i = 0; i < skin.vertices.size(); ++i) {
		const auto index = indexed ? skin.vertexInfluences[i] : i;

		if (index >= skin.influences.size()) {
			throw std::invalid_argument("Invalid mesh skin influence");
		}

		const auto& influence = skin.influences[index];

		for (std::size_t j = 0; j < 4; ++j) {
			if (influence.weights[j] && influence.bones[j] >= skin.boneCount) {
				throw std::invalid_argument("Invalid mesh skin bone");
			}
		}

		const auto& vertex = skin.vertices[i];
		input.push_back(
			{vertex.position, std::bit_cast<std::uint32_t>(vertex.normal),
				std::bit_cast<std::uint32_t>(influence.weights), std::bit_cast<std::uint32_t>(influence.bones)});
	}

	const auto bytes = std::as_bytes(std::span(input));
	const auto boneCount = skin.boneCount;
	auto result = std::make_unique<VulkanMeshSkin>(arena, bytes.size() + boneCount * sizeof(Matrix4), boneCount);
	const auto& allocation = result->allocation;

	if (arena.page_size(allocation.page) > maximumRange) {
		return {};
	}

	result->sets = {descriptor(arena, allocation.page), descriptor(arena, target.page)};
	result->dispatch = {
		static_cast<std::uint32_t>(allocation.offset / 4), static_cast<std::uint32_t>(target.offset / 4),
		static_cast<std::uint32_t>((allocation.offset + bytes.size()) / 4), static_cast<std::uint32_t>(input.size())
	};
	result->pose.reserve(boneCount);
	const VulkanTransferSegment segment {bytes, 0};
	arena.upload(allocation, bytes.size(), std::span(&segment, 1));
	return result;
}

void VulkanSkinning::update(VulkanMeshSkin& skin, std::span<const Matrix4> bones) {
	if (bones.size() != skin.boneCount) {
		throw std::invalid_argument("Pose does not match the bound skeleton");
	}

	if (!skin.pose.empty() && std::memcmp(skin.pose.data(), bones.data(), bones.size_bytes()) == 0) {
		return;
	}

	if (!skin.queued) {
		poses.push_back(&skin);
		skin.queued = true;
	}

	skin.pose.assign(bones.begin(), bones.end());
}

void VulkanSkinning::cancel(VulkanMeshSkin& skin) noexcept {
	if (skin.queued) {
		std::erase(poses, &skin);
		skin.queued = false;
	}

	skin.pose.clear();
}

void VulkanSkinning::record(VkCommandBuffer command) {
	for (const auto* skin : poses) {
		vkCmdUpdateBuffer(command, skin->arena.buffer(skin->allocation.page), VkDeviceSize(skin->dispatch.bones) * 4,
			skin->pose.size() * sizeof(Matrix4), skin->pose.data());
	}

	const VkMemoryBarrier ready {
		VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT,
		VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT
	};
	vkCmdPipelineBarrier(command,
		VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
		VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &ready, 0, nullptr, 0, nullptr);

	vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
	std::array<VkDescriptorSet, 2> bound {};

	for (auto* skin : poses) {
		if (skin->sets != bound) {
			bound = skin->sets;
			vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 2, bound.data(), 0, nullptr);
		}

		vkCmdPushConstants(command, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(skin->dispatch), &skin->dispatch);
		vkCmdDispatch(command, (skin->dispatch.vertexCount + 63) / 64, 1, 1);
		skin->queued = false;
	}

	poses.clear();
}

}
