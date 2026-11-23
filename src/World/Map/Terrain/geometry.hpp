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

class TerrainGeometry final {
public:
	static constexpr std::size_t VertexCount = 16 * 16 * 145;
	static constexpr std::size_t LevelCount = 3;
	static constexpr std::size_t ClusterSize = 4;
	static constexpr std::size_t ClustersPerAxis = 4;
	static constexpr std::size_t ClusterCount = ClustersPerAxis * ClustersPerAxis;

	explicit TerrainGeometry(const Adt& adt);

	[[nodiscard]] const std::array<std::uint8_t, 4>& chunk_textures(std::size_t chunk) const;
	[[nodiscard]] const RenderClusterBounds& bounds(std::size_t cluster) const;
	[[nodiscard]] bool regular_topology() const noexcept;
	[[nodiscard]] std::span<const MeshVertex> vertices() const noexcept;
	[[nodiscard]] std::span<const std::uint16_t> indices(std::size_t cluster, std::size_t level) const;

private:
	static constexpr std::size_t CellsPerChunk = 8;
	static constexpr std::size_t VerticesPerChunk = 145;
	static constexpr float CellSize = 4.1666665F;
	static constexpr float HalfCellSize = CellSize * 0.5F;

	void append_vertices(const Adt& adt, std::size_t chunkX, std::size_t chunkY, std::uint16_t alphaLayer);
	using IndexLevels = std::array<std::vector<std::uint16_t>, LevelCount>;
	[[nodiscard]] static const std::array<IndexLevels, ClusterCount>& regular_indices();
	static void append_indices(IndexLevels& levels, std::size_t chunk, std::uint32_t holes);
	static void append_cell(std::vector<std::uint16_t>& indices, std::uint16_t chunkOffset, std::size_t row,
		std::size_t column);
	[[nodiscard]] static bool has_hole(std::uint32_t holes, std::size_t row, std::size_t column, std::size_t step);

	std::array<RenderClusterBounds, ClusterCount> clusterBounds;
	std::vector<MeshVertex> terrainVertices;
	std::array<IndexLevels, ClusterCount> terrainIndices;
	std::array<bool, ClusterCount> hasHoles {};
};

}
