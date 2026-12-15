#pragma once

#include "Render/Mesh/data.hpp"
#include "Render/Vulkan/Draw/draw.hpp"
#include "Render/Vulkan/Mesh/allocation.hpp"

#include <volk.h>

#include <cstddef>
#include <cstdint>
#include <vector>
#include <memory>

namespace Northrend {

class VulkanMeshArena;
class VulkanMeshSkin;

class VulkanMesh final {
	friend class VulkanMeshStore;

public:
	VulkanMesh(VulkanMeshArena& arena, const MeshData& data);
	~VulkanMesh();

	VulkanMesh(const VulkanMesh&) = delete;
	VulkanMesh& operator=(const VulkanMesh&) = delete;

	[[nodiscard]] VulkanDraw draw(std::size_t section, std::size_t level) const;
	[[nodiscard]] VkIndexType index_type() const noexcept;
	[[nodiscard]] std::size_t page() const noexcept;

private:
	struct Level final {
		VkDeviceSize indexOffset;
		std::uint32_t indexCount;
		std::uint32_t firstVertex;
	};

	[[nodiscard]] static VkIndexType vulkan_index_type(MeshIndexType type) noexcept;

	VulkanMeshArena& arena;
	VulkanMeshAllocation allocation;
	std::vector<Level> levels;
	std::unique_ptr<VulkanMeshSkin> skin;
	std::size_t vertexBytes;
	std::vector<std::byte> pendingVertices, pendingEffects;
	VulkanMeshAllocation effectAllocation {};
	VkDescriptorBufferInfo effectBuffer {};
	std::size_t levelsPerSection;
	VkIndexType indexType;
};

}
