#pragma once

#include "Render/Mesh/data.hpp"
#include "Render/Mesh/mesh.hpp"
#include "Render/Mesh/skin.hpp"
#include "Math/matrix.hpp"
#include "Render/Vulkan/Mesh/arena.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace Northrend {

class VulkanDevice;
class VulkanMesh;
class VulkanSkinning;

class VulkanMeshStore final {
public:
	explicit VulkanMeshStore(VulkanDevice& device) noexcept;
	~VulkanMeshStore();

	VulkanMeshStore(const VulkanMeshStore&) = delete;
	VulkanMeshStore& operator=(const VulkanMeshStore&) = delete;

	void store(MeshHandle handle, const MeshData& data);
	void replace(MeshHandle handle, const MeshData& data, std::uint64_t retirementSerial);
	[[nodiscard]] bool bind_skin(MeshHandle handle, const MeshSkin& skin);
	void update_pose(MeshHandle handle, std::span<const Matrix4> bones);
	void store_effects(MeshHandle handle, std::span<const std::byte> data);
	void update_effects(MeshHandle handle, std::span<const std::byte> data);
	[[nodiscard]] VkDescriptorBufferInfo effects(MeshHandle handle) const noexcept;
	void update_vertices(MeshHandle handle, std::span<const std::byte> vertices);
	[[nodiscard]] bool vertices_pending() const noexcept;
	void record_vertices(VkCommandBuffer command);
	void erase(MeshHandle handle, std::uint64_t retirementSerial);
	void collect(std::uint64_t completedSerial) noexcept;
	[[nodiscard]] const VulkanMesh* find(MeshHandle handle) const noexcept;
	[[nodiscard]] VkBuffer buffer(std::size_t page) const noexcept;
	[[nodiscard]] std::size_t page_count() const noexcept;
	[[nodiscard]] std::uint64_t revision() const noexcept;

	[[nodiscard]] std::uint64_t revision(MeshHandle handle) const noexcept {
		const auto id = handle.id();
		return id != 0 && id <= handleRevisions.size() ? handleRevisions[id - 1] : 0;
	}

private:
	VulkanDevice& device;
	VulkanMeshArena arena;
	std::unique_ptr<VulkanSkinning> skinning;
	std::vector<VulkanMesh*> updates;
	std::vector<std::unique_ptr<VulkanMesh>> meshes;
	std::vector<std::pair<std::uint64_t, std::unique_ptr<VulkanMesh>>> retired;
	std::vector<std::uint64_t> handleRevisions;
	std::uint64_t currentRevision = 0;
};

}
