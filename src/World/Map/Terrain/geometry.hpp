#pragma once

#include "Render/Mesh/vertex.hpp"
#include "Render/Cluster/bounds.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace Northrend {

class Adt;
class TerrainPayload;

class TerrainGeometry final {
public:
	static constexpr std::size_t VertexCount = 16 * 16 * 145;
	static constexpr std::size_t ClusterSize = 4;
	static constexpr std::size_t ClustersPerAxis = 4;
	static constexpr std::size_t ClusterCount = ClustersPerAxis * ClustersPerAxis;

	static constexpr std::array<float, 3> HeightErrors {0.35F, 0.85F, 1.75F};
	static constexpr std::size_t LevelCount = HeightErrors.size() + 1;
	TerrainGeometry(const Adt& adt, const TerrainPayload& payload);

	[[nodiscard]] const std::array<std::uint8_t, 4>& chunk_textures(std::size_t chunk) const;
	[[nodiscard]] const RenderClusterBounds& bounds(std::size_t cluster) const;
	[[nodiscard]] bool regular_topology() const noexcept;
	[[nodiscard]] std::span<const MeshVertex> vertices() const noexcept;
	[[nodiscard]] std::span<const std::uint16_t> indices(std::size_t cluster, std::size_t level = 0) const;

private:
	static constexpr std::size_t CellsPerChunk = 8;
	static constexpr std::size_t VerticesPerChunk = 145;
	static constexpr float CellSize = 4.1666665F;
	static constexpr float HalfCellSize = CellSize * 0.5F;

	void append_vertices(const Adt& adt, std::size_t chunkX, std::size_t chunkY, const TerrainPayload& payload);
	using ClusterIndices = std::array<std::vector<std::uint16_t>, ClusterCount>;
	[[nodiscard]] static const ClusterIndices& regular_indices();
	static void append_indices(std::vector<std::uint16_t>& indices, std::size_t chunk, std::uint32_t holes);
	static void append_cell(std::vector<std::uint16_t>& indices, std::uint16_t chunkOffset, std::size_t row,
		std::size_t column);

	std::array<RenderClusterBounds, ClusterCount> clusterBounds;
	std::vector<MeshVertex> terrainVertices;
	ClusterIndices terrainIndices;
	std::array<ClusterIndices, LevelCount - 1> distantIndices;
	std::array<bool, ClusterCount> hasHoles {};
};

}
