#include "Render/Vulkan/Mesh/mesh.hpp"

#include "Render/Vulkan/Mesh/arena.hpp"
#include "Render/Mesh/vertex.hpp"

#include <limits>
#include <stdexcept>

namespace Northrend {

VulkanMesh::VulkanMesh(VulkanMeshArena& arena, const MeshData& data) :
	arena(arena), allocation(), levelsPerSection(data.level_count()), indexType(vulkan_index_type(data.index_type())) {
	const std::span<const std::byte> vertices = data.vertices();
	const std::span<const MeshLevel> sourceLevels = data.levels();
	const std::size_t indexSize = this->indexType == VK_INDEX_TYPE_UINT16 ? sizeof(std::uint16_t) :
																			sizeof(std::uint32_t);
	const std::size_t remainder = vertices.size_bytes() % indexSize;
	const std::size_t padding = remainder == 0 ? 0 : indexSize - remainder;
	VkDeviceSize offset = 0;
	this->levels.resize(sourceLevels.size());
	std::vector<VulkanTransferSegment> segments;
	segments.reserve(sourceLevels.size() + 1);

	for (std::size_t lod = 0; lod < this->levelsPerSection; ++lod) {
		for (std::size_t index = lod; index < sourceLevels.size(); index += this->levelsPerSection) {
			const MeshLevel& level = sourceLevels[index];
			this->levels[index] =
				Level {.indexOffset = offset, .indexCount = level.indexCount, .firstVertex = level.firstVertex};

			if (!level.indices.empty()) {
				segments.push_back({.data = level.indices, .offset = offset});
			}

			if (level.indices.size_bytes() > std::numeric_limits<VkDeviceSize>::max() - offset) {
				throw std::overflow_error("Vulkan mesh size overflow");
			}

			offset += level.indices.size_bytes();
		}
	}

	const VulkanTransferSegment vertexSegment {.data = vertices, .offset = 0};

	if (data.reusable_indices()) {
		if (const auto shared = this->arena.allocate_with_shared_indices(vertices.size_bytes(), offset, segments)) {
			this->allocation = shared->vertices;
			this->indexBase = shared->indexOffset;

			try {
				this->arena.upload(this->allocation, vertices.size_bytes(), std::span(&vertexSegment, 1));
			} catch (...) {
				this->arena.release(this->allocation);
				throw;
			}
			return;
		}
	}

	const auto vertexSize = vertices.size_bytes() + padding;

	if (offset > std::numeric_limits<VkDeviceSize>::max() - vertexSize) {
		throw std::overflow_error("Vulkan mesh size overflow");
	}

	for (auto& segment : segments) {
		segment.offset += vertexSize;
	}

	segments.push_back(vertexSegment);
	offset += vertexSize;
	this->allocation = this->arena.allocate(offset);
	this->indexBase = this->allocation.offset + vertexSize;

	try {
		this->arena.upload(this->allocation, offset, segments);
	} catch (...) {
		this->arena.release(this->allocation);
		throw;
	}
}

VulkanMesh::~VulkanMesh() {
	this->arena.release(this->allocation);
}

VkIndexType VulkanMesh::vulkan_index_type(const MeshIndexType type) noexcept {
	return type == MeshIndexType::unsigned16 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32;
}

VulkanDraw VulkanMesh::draw(const std::size_t section, const std::size_t level) const {
	if (section >= this->levels.size() / this->levelsPerSection || level >= this->levelsPerSection) {
		throw std::out_of_range("Vulkan mesh section or level is outside the mesh");
	}

	const Level& selected = this->levels[section * this->levelsPerSection + level];
	const VkDeviceSize indexSize = this->indexType == VK_INDEX_TYPE_UINT16 ? sizeof(std::uint16_t) :
																			 sizeof(std::uint32_t);
	const VkDeviceSize absoluteIndexOffset = this->indexBase + selected.indexOffset;
	const VkDeviceSize firstIndex = absoluteIndexOffset / indexSize;

	if (this->allocation.offset % sizeof(MeshVertex) != 0) {
		throw std::runtime_error("Vulkan mesh allocation is not aligned to its vertex layout");
	}

	const VkDeviceSize vertexOffset = this->allocation.offset / sizeof(MeshVertex) + selected.firstVertex;

	if (firstIndex > std::numeric_limits<std::uint32_t>::max() ||
		vertexOffset > static_cast<VkDeviceSize>(std::numeric_limits<std::int32_t>::max())) {
		throw std::overflow_error("Vulkan mesh arena offset exceeds indexed drawing limits");
	}

	return VulkanDraw {
		.indexCount = selected.indexCount,
		.firstIndex = static_cast<std::uint32_t>(firstIndex),
		.vertexOffset = static_cast<std::int32_t>(vertexOffset),
		.firstInstance = 0,
		.instanceCount = 1,
		.detailLevel = 0,
		.material = {}
	};
}

VkIndexType VulkanMesh::index_type() const noexcept {
	return this->indexType;
}

std::size_t VulkanMesh::page() const noexcept {
	return this->allocation.page;
}

}
