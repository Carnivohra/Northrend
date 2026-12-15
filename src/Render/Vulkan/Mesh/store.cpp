#include "Render/Vulkan/Mesh/store.hpp"

#include "Render/Vulkan/device.hpp"
#include "Render/Vulkan/Mesh/mesh.hpp"
#include "Render/Vulkan/Mesh/skinning.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

namespace Northrend {

VulkanMeshStore::VulkanMeshStore(VulkanDevice& device) noexcept : device(device), arena(device) {}

VulkanMeshStore::~VulkanMeshStore() = default;

void VulkanMeshStore::store(const MeshHandle handle, const MeshData& data) {
	if (!handle) {
		throw std::invalid_argument("Cannot store a Vulkan mesh without a handle");
	}

	const std::uint64_t rawIndex = handle.id() - 1;

	if (rawIndex >= std::numeric_limits<std::size_t>::max()) {
		throw std::overflow_error("Mesh handle exceeds the platform index range");
	}

	const std::size_t index = static_cast<std::size_t>(rawIndex);

	if (this->meshes.size() <= index) {
		handleRevisions.resize(index + 1);
		this->meshes.resize(index + 1);
	}

	if (this->meshes[index]) {
		throw std::invalid_argument("A Vulkan mesh already exists for this handle");
	}

	this->meshes[index] = std::make_unique<VulkanMesh>(this->arena, data);
	handleRevisions[index] = ++this->currentRevision;
}

void VulkanMeshStore::replace(MeshHandle handle, const MeshData& data, std::uint64_t retirementSerial) {
	if (!this->find(handle)) {
		throw std::invalid_argument("Cannot replace a missing Vulkan mesh");
	}

	this->retired.reserve(this->retired.size() + 1);
	auto replacement = std::make_unique<VulkanMesh>(this->arena, data);
	this->erase(handle, retirementSerial);
	this->meshes[handle.id() - 1] = std::move(replacement);
}

bool VulkanMeshStore::bind_skin(MeshHandle handle, const MeshSkin& skin) {
	if (!this->find(handle)) {
		throw std::invalid_argument("Cannot bind a skin to a missing mesh");
	}

	auto& mesh = *meshes[handle.id() - 1];

	if (mesh.skin || mesh.vertexBytes != skin.vertices.size_bytes()) {
		throw std::invalid_argument("Mesh skin does not match the target mesh");
	}

	if (!skinning) {
		skinning = std::make_unique<VulkanSkinning>(device.handle(), device.physical());
	}

	mesh.skin = skinning->bind(arena, mesh.allocation, skin);
	return static_cast<bool>(mesh.skin);
}

void VulkanMeshStore::update_pose(MeshHandle handle, std::span<const Matrix4> bones) {
	if (!find(handle) || !meshes[handle.id() - 1]->skin) {
		throw std::invalid_argument("Cannot animate a mesh without a bound skin");
	}

	skinning->update(*meshes[handle.id() - 1]->skin, bones);
}

VkDescriptorBufferInfo VulkanMeshStore::effects(MeshHandle handle) const noexcept {
	const auto* mesh = find(handle);
	return mesh ? mesh->effectBuffer : VkDescriptorBufferInfo {};
}

void VulkanMeshStore::store_effects(MeshHandle handle, std::span<const std::byte> data) {
	VkPhysicalDeviceProperties properties;
	vkGetPhysicalDeviceProperties(device.physical(), &properties);
	const auto alignment = properties.limits.minStorageBufferOffsetAlignment;
	if (!find(handle) || effects(handle).buffer || data.empty() || data.size() % 16 ||
		data.size() > properties.limits.maxStorageBufferRange) {
		throw std::invalid_argument("Invalid mesh effect storage");
	}

	auto& mesh = *meshes[handle.id() - 1];
	mesh.effectAllocation = arena.allocate(data.size() + alignment - 1);
	const auto offset = (mesh.effectAllocation.offset + alignment - 1) & ~(alignment - 1);
	mesh.effectBuffer = {buffer(mesh.effectAllocation.page), offset, data.size()};
	update_effects(handle, data);
}

void VulkanMeshStore::update_effects(MeshHandle handle, std::span<const std::byte> data) {
	if (data.empty() || data.size() % 16 || data.size() > effects(handle).range) {
		throw std::invalid_argument("Invalid mesh effect update");
	}

	auto& mesh = *meshes[handle.id() - 1];
	mesh.pendingEffects.reserve(data.size());
	if (mesh.pendingEffects.empty() && mesh.pendingVertices.empty()) {
		updates.push_back(&mesh);
	}
	mesh.pendingEffects.resize(std::max(mesh.pendingEffects.size(), data.size()));
	std::ranges::copy(data, mesh.pendingEffects.begin());
}

void VulkanMeshStore::update_vertices(MeshHandle handle, std::span<const std::byte> vertices) {
	if (!this->find(handle)) {
		throw std::invalid_argument("Cannot animate a missing mesh");
	}

	auto& mesh = *this->meshes[handle.id() - 1];

	if (mesh.vertexBytes != vertices.size() || vertices.size() % 4 != 0) {
		throw std::invalid_argument("Invalid Vulkan vertex update size");
	}

	if (mesh.pendingVertices.empty()) {
		mesh.pendingVertices.reserve(vertices.size());
		if (mesh.pendingEffects.empty()) {
			this->updates.push_back(&mesh);
		}
	}

	mesh.pendingVertices.assign(vertices.begin(), vertices.end());

	if (mesh.skin) {
		skinning->cancel(*mesh.skin);
	}
}

bool VulkanMeshStore::vertices_pending() const noexcept {
	return !updates.empty() || (skinning && skinning->pending());
}

void VulkanMeshStore::record_vertices(VkCommandBuffer command) {
	const VkMemoryBarrier before {
		.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
		.pNext = nullptr,
		.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT,
		.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT
	};
	vkCmdPipelineBarrier(command,
		VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT |
			VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
		VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &before, 0, nullptr, 0, nullptr);

	const auto upload = [&](VkBuffer buffer, VkDeviceSize start, std::vector<std::byte>& pending) {
		auto bytes = std::span(pending);
		while (!bytes.empty()) {
			const auto chunk = bytes.first(std::min<std::size_t>(65536, bytes.size()));
			vkCmdUpdateBuffer(command, buffer, start, chunk.size(), chunk.data());
			start += chunk.size();
			bytes = bytes.subspan(chunk.size());
		}
		pending.clear();
	};

	for (auto* mesh : updates) {
		upload(buffer(mesh->allocation.page), mesh->allocation.offset, mesh->pendingVertices);
		upload(mesh->effectBuffer.buffer, mesh->effectBuffer.offset, mesh->pendingEffects);
	}

	this->updates.clear();

	if (skinning && skinning->pending()) {
		skinning->record(command);
	}

	const VkMemoryBarrier after {
		.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
		.pNext = nullptr,
		.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT,
		.dstAccessMask = VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_SHADER_READ_BIT
	};
	vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
		VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT, 0, 1, &after, 0, nullptr, 0, nullptr);
}

void VulkanMeshStore::erase(const MeshHandle handle, const std::uint64_t retirementSerial) {
	if (!handle) {
		return;
	}

	const std::uint64_t index = handle.id() - 1;

	if (index >= this->meshes.size() || !this->meshes[static_cast<std::size_t>(index)]) {
		return;
	}

	if (!this->meshes[index]->pendingVertices.empty() || !this->meshes[index]->pendingEffects.empty()) {
		std::erase(this->updates, this->meshes[index].get());
	}

	if (this->meshes[index]->skin) {
		skinning->cancel(*this->meshes[index]->skin);
	}

	this->retired.emplace_back(retirementSerial, std::move(this->meshes[static_cast<std::size_t>(index)]));
	handleRevisions[index] = ++this->currentRevision;
}

void VulkanMeshStore::collect(const std::uint64_t completedSerial) noexcept {
	std::erase_if(this->retired, [completedSerial](const auto& entry) { return entry.first <= completedSerial; });
}

const VulkanMesh* VulkanMeshStore::find(MeshHandle handle) const noexcept {
	if (!handle) {
		return nullptr;
	}

	const std::uint64_t index = handle.id() - 1;

	if (index >= this->meshes.size()) {
		return nullptr;
	}

	return this->meshes[static_cast<std::size_t>(index)].get();
}

VkBuffer VulkanMeshStore::buffer(const std::size_t page) const noexcept {
	return this->arena.buffer(page);
}

std::size_t VulkanMeshStore::page_count() const noexcept {
	return this->arena.page_count();
}

std::uint64_t VulkanMeshStore::revision() const noexcept {
	return this->currentRevision + this->arena.page_count();
}

}
