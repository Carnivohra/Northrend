#include "World/Map/Terrain/geometry.hpp"

#include "Asset/Format/ADT/adt.hpp"
#include "World/Map/Terrain/payload.hpp"

#include <algorithm>
#include <limits>

namespace Northrend {

static_assert(TerrainGeometry::VertexCount - 1 <= std::numeric_limits<std::uint16_t>::max());

namespace {

constexpr auto ChunkVertexIndex = [] {
	std::array<std::uint16_t, Adt::HeightsPerChunk> indices {};
	indices.fill(Adt::HeightsPerChunk);
	std::uint16_t next = 0;

	for (const std::size_t step : {4U, 2U}) {
		for (std::size_t row = 0; row <= 8; row += step) {
			for (std::size_t column = 0; column <= 8; column += step) {
				auto& index = indices[row * 17 + column];

				if (index == Adt::HeightsPerChunk) {
					index = next++;
				}
			}
		}
	}
	for (auto& index : indices) {
		if (index == Adt::HeightsPerChunk) {
			index = next++;
		}
	}
	return indices;
}();

constexpr auto TileVertexIndex = [] {
	std::array<std::uint16_t, TerrainGeometry::VertexCount> indices {};
	constexpr auto side = TerrainGeometry::ClusterSize;
	constexpr auto chunks = side * side;
	constexpr auto coarse = 9U;
	constexpr auto medium = 25U;

	for (std::size_t chunk = 0; chunk < Adt::ChunkCount; ++chunk) {
		const auto x = chunk % Adt::Size;
		const auto y = chunk / Adt::Size;
		const auto cluster = (y / side) * TerrainGeometry::ClustersPerAxis + x / side;
		const auto base = cluster * chunks * Adt::HeightsPerChunk;
		const auto local = (y % side) * side + x % side;

		for (std::size_t vertex = 0; vertex < Adt::HeightsPerChunk; ++vertex) {
			const auto rank = ChunkVertexIndex[vertex];
			std::size_t index = local * coarse + rank;

			if (rank >= medium) {
				index = chunks * medium + local * (Adt::HeightsPerChunk - medium) + rank - medium;
			} else if (rank >= coarse) {
				index = chunks * coarse + local * (medium - coarse) + rank - coarse;
			}

			indices[chunk * Adt::HeightsPerChunk + vertex] = static_cast<std::uint16_t>(base + index);
		}
	}
	return indices;
}();

}

TerrainGeometry::TerrainGeometry(const Adt& adt) {
	this->terrainVertices.resize(VertexCount);
	constexpr float highest = std::numeric_limits<float>::max();
	constexpr float lowest = std::numeric_limits<float>::lowest();
	this->clusterBounds.fill(
		RenderClusterBounds {.minimum = {highest, highest, highest}, .maximum = {lowest, lowest, lowest}});
	const TerrainPayload::LayerLayout layers(adt);

	for (std::size_t y = 0; y < Adt::Size; ++y) {
		for (std::size_t x = 0; x < Adt::Size; ++x) {
			if (adt.holes(x, y) != 0) {
				this->hasHoles[(y / ClusterSize) * ClustersPerAxis + x / ClusterSize] = true;
			}
		}
	}

	for (std::size_t y = 0; y < Adt::Size; ++y) {
		for (std::size_t x = 0; x < Adt::Size; ++x) {
			const std::size_t chunk = y * Adt::Size + x;
			this->append_vertices(adt, x, y, layers.indices[chunk]);
			const std::size_t cluster = (y / ClusterSize) * ClustersPerAxis + x / ClusterSize;

			if (this->hasHoles[cluster]) {
				append_indices(this->terrainIndices[cluster], chunk, adt.holes(x, y));
			}
		}
	}
}

const std::array<std::uint8_t, 4>& TerrainGeometry::chunk_textures(const std::size_t chunk) const {
	if (chunk >= Adt::ChunkCount) {
		throw std::out_of_range("Terrain chunk index is outside the tile");
	}

	return this->terrainVertices[TileVertexIndex[chunk * VerticesPerChunk]].textures;
}

const RenderClusterBounds& TerrainGeometry::bounds(const std::size_t cluster) const {
	return this->clusterBounds.at(cluster);
}

bool TerrainGeometry::regular_topology() const noexcept {
	return std::ranges::find(this->hasHoles, true) == this->hasHoles.end();
}

std::span<const MeshVertex> TerrainGeometry::vertices() const noexcept {
	return this->terrainVertices;
}

std::span<const std::uint16_t> TerrainGeometry::indices(const std::size_t cluster, const std::size_t level) const {
	const auto& indices = this->hasHoles.at(cluster) ? this->terrainIndices : regular_indices();
	return indices[cluster].at(level);
}

const std::array<TerrainGeometry::IndexLevels, TerrainGeometry::ClusterCount>& TerrainGeometry::regular_indices() {
	static const auto indices = [] {
		std::array<IndexLevels, ClusterCount> result;

		for (std::size_t y = 0; y < Adt::Size; ++y) {
			for (std::size_t x = 0; x < Adt::Size; ++x) {
				auto& cluster = result[(y / ClusterSize) * ClustersPerAxis + x / ClusterSize];
				append_indices(cluster, y * Adt::Size + x, 0);
			}
		}

		return result;
	}();

	return indices;
}

void TerrainGeometry::append_vertices(const Adt& adt, const std::size_t chunkX, const std::size_t chunkY,
	const std::uint16_t alphaLayer) {
	const float baseX = adt.position_x(chunkX, chunkY);
	const float baseY = adt.position_y(chunkX, chunkY);
	const std::size_t layerCount = adt.layer_count(chunkX, chunkY);
	static_assert(Adt::ChunkCount <= 256 && Adt::MaximumLayers <= 4 && Adt::Size <= 16);
	const std::uint32_t material = alphaLayer |
		(static_cast<std::uint32_t>(std::max(layerCount, std::size_t {1})) - 1U) << 8 |
		static_cast<std::uint32_t>(chunkX) << 10 | static_cast<std::uint32_t>(chunkY) << 14;
	const std::uint32_t baseTexture = layerCount == 0 ? 0 : adt.layer_texture(chunkX, chunkY, 0);
	std::array<std::uint8_t, Adt::MaximumLayers> textures;

	for (std::size_t layer = 0; layer < textures.size(); ++layer) {
		const std::uint32_t texture = layer < layerCount ? adt.layer_texture(chunkX, chunkY, layer) : baseTexture;

		if (texture > std::numeric_limits<std::uint8_t>::max()) {
			throw std::overflow_error("ADT terrain texture index exceeds the vertex layout");
		}

		textures[layer] = static_cast<std::uint8_t>(texture);
	}

	const std::size_t firstVertex = (chunkY * Adt::Size + chunkX) * VerticesPerChunk;
	for (std::size_t row = 0; row <= CellsPerChunk; ++row) {
		const float x = baseX - static_cast<float>(row) * CellSize;
		const std::size_t rowOffset = row * (CellsPerChunk * 2 + 1);

		for (std::size_t column = 0; column <= CellsPerChunk; ++column) {
			const std::size_t vertex = rowOffset + column;
			const std::array<std::int8_t, 3> normal = adt.normal(chunkX, chunkY, vertex);
			this->terrainVertices[TileVertexIndex[firstVertex + vertex]] = MeshVertex {
				.position =
					Vector3 {
						.x = x,
						.y = baseY - static_cast<float>(column) * CellSize,
						.z = adt.height(chunkX, chunkY, vertex)
					},
				.normal = {normal[0], normal[1], normal[2], 0},
				.textureCoordinates =
					{static_cast<float>(column) / CellsPerChunk, static_cast<float>(row) / CellsPerChunk},
				.textures = textures,
				.material = material
			};
		}

		if (row == CellsPerChunk) {
			continue;
		}

		for (std::size_t column = 0; column < CellsPerChunk; ++column) {
			const std::size_t vertex = rowOffset + CellsPerChunk + 1 + column;
			const std::array<std::int8_t, 3> normal = adt.normal(chunkX, chunkY, vertex);
			this->terrainVertices[TileVertexIndex[firstVertex + vertex]] = MeshVertex {
				.position =
					Vector3 {
						.x = x - HalfCellSize,
						.y = baseY - static_cast<float>(column) * CellSize - HalfCellSize,
						.z = adt.height(chunkX, chunkY, vertex)
					},
				.normal = {normal[0], normal[1], normal[2], 0},
				.textureCoordinates =
					{(static_cast<float>(column) + 0.5F) / CellsPerChunk,
						(static_cast<float>(row) + 0.5F) / CellsPerChunk},
				.textures = textures,
				.material = material
			};
		}
	}
	auto& bounds = this->clusterBounds[(chunkY / ClusterSize) * ClustersPerAxis + chunkX / ClusterSize];

	for (const auto i : std::span(TileVertexIndex).subspan(firstVertex, VerticesPerChunk)) {
		const auto& vertex = this->terrainVertices[i];
		bounds.minimum.x = std::min(bounds.minimum.x, vertex.position.x);
		bounds.minimum.y = std::min(bounds.minimum.y, vertex.position.y);
		bounds.minimum.z = std::min(bounds.minimum.z, vertex.position.z);
		bounds.maximum.x = std::max(bounds.maximum.x, vertex.position.x);
		bounds.maximum.y = std::max(bounds.maximum.y, vertex.position.y);
		bounds.maximum.z = std::max(bounds.maximum.z, vertex.position.z);
	}
}

void TerrainGeometry::append_indices(IndexLevels& levels, const std::size_t chunk, const std::uint32_t holes) {
	const auto chunkOffset = static_cast<std::uint16_t>(chunk * VerticesPerChunk);

	for (std::size_t level = 0; level < LevelCount; ++level) {
		const std::size_t step = std::size_t {1} << level;
		auto& indices = levels[level];
		const auto firstIndex = indices.size();

		for (std::size_t row = 0; row < CellsPerChunk; row += step) {
			const std::uint16_t rowOffset = static_cast<std::uint16_t>(chunkOffset + row * 17);

			for (std::size_t column = 0; column < CellsPerChunk; column += step) {
				if (level == 0) {
					if (!has_hole(holes, row, column, 1)) {
						append_cell(indices, chunkOffset, row, column);
					}

					continue;
				}

				if (has_hole(holes, row, column, step)) {
					for (std::size_t fineRow = row; fineRow < row + step; ++fineRow) {
						for (std::size_t fineColumn = column; fineColumn < column + step; ++fineColumn) {
							if (!has_hole(holes, fineRow, fineColumn, 1)) {
								append_cell(indices, chunkOffset, fineRow, fineColumn);
							}
						}
					}

					continue;
				}

				const std::uint16_t topLeft = static_cast<std::uint16_t>(rowOffset + column);
				const std::uint16_t topRight = static_cast<std::uint16_t>(topLeft + step);
				const std::uint16_t bottomLeft = static_cast<std::uint16_t>(topLeft + step * 17);
				const std::uint16_t bottomRight = static_cast<std::uint16_t>(bottomLeft + step);

				// Mixed LODs must use the same height samples on both sides of a cluster boundary.
				const bool left = chunk % ClusterSize == 0 && column == 0;
				const bool right = chunk % ClusterSize == ClusterSize - 1 && column + step == CellsPerChunk;
				const auto clusterRow = chunk / Adt::Size % ClusterSize;
				const bool top = clusterRow == 0 && row == 0;
				const bool bottom = clusterRow == ClusterSize - 1 && row + step == CellsPerChunk;
				if (!left && !right && !top && !bottom) {
					indices.insert(indices.end(), {topLeft, bottomLeft, bottomRight, topLeft, bottomRight, topRight});
					continue;
				}

				// Fan from a corner touching two unsplit edges. Only the two opposite edges need triangles.
				const std::array corners {topLeft, bottomLeft, bottomRight, topRight};
				const std::array split {left, bottom, right, top};
				const unsigned anchor = left ? (top ? 2U : 3U) : (top ? 1U : 0U);
				for (unsigned side = 1; side <= 2; ++side) {
					const unsigned edge = (anchor + side) % 4;
					const int first = corners[edge];
					const int last = corners[(edge + 1) % 4];
					const int count = split[edge] ? static_cast<int>(step) : 1;
					const int stride = (last - first) / count;
					for (int v = first; v != last; v += stride) {
						indices.insert(indices.end(),
							{corners[anchor], static_cast<std::uint16_t>(v), static_cast<std::uint16_t>(v + stride)});
					}
				}
			}
		}
		for (auto& index : std::span(indices).subspan(firstIndex)) {
			index = TileVertexIndex[index];
		}
	}
}

void TerrainGeometry::append_cell(std::vector<std::uint16_t>& indices, const std::uint16_t chunkOffset,
	const std::size_t row, const std::size_t column) {
	const std::uint16_t topLeft = static_cast<std::uint16_t>(chunkOffset + row * 17 + column);
	const std::uint16_t topRight = static_cast<std::uint16_t>(topLeft + 1);
	const std::uint16_t center = static_cast<std::uint16_t>(topLeft + 9);
	const std::uint16_t bottomLeft = static_cast<std::uint16_t>(topLeft + 17);
	const std::uint16_t bottomRight = static_cast<std::uint16_t>(topLeft + 18);

	indices.insert(indices.end(),
		{center, topLeft, bottomLeft, center, topRight, topLeft, center, bottomRight, topRight, center, bottomLeft,
			bottomRight});
}

bool TerrainGeometry::has_hole(const std::uint32_t holes, const std::size_t row, const std::size_t column,
	const std::size_t step) {
	const std::size_t lastRow = std::min(row + step, CellsPerChunk);
	const std::size_t lastColumn = std::min(column + step, CellsPerChunk);

	for (std::size_t cellRow = row; cellRow < lastRow; ++cellRow) {
		for (std::size_t cellColumn = column; cellColumn < lastColumn; ++cellColumn) {
			const std::size_t hole = (cellRow / 2) * 4 + cellColumn / 2;

			if ((holes & (std::uint32_t {1} << hole)) != 0) {
				return true;
			}
		}
	}

	return false;
}

}
