#include "World/Map/Terrain/geometry.hpp"

#include "Asset/Format/ADT/adt.hpp"
#include "World/Map/Terrain/payload.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace Northrend {

static_assert(TerrainGeometry::VertexCount - 1 <= std::numeric_limits<std::uint16_t>::max());

namespace {

// A chunk consists of two binary triangle trees. The midpoint shared by a diamond
// must make the same split on both sides. At full depth the leaves are the ADT triangles.
struct Triangle {
	int a, b, apex;
};

constexpr auto ChunkTree = [] {
	std::array<Triangle, 510> tree {};
	tree[0] = {0, 144, 136};
	tree[1] = {144, 0, 8};

	for (int i = 0; i < 254; ++i) {
		const auto [a, b, c] = tree[i];
		const int mid = (a + b) / 2;
		tree[i * 2 + 2] = {c, a, mid};
		tree[i * 2 + 3] = {b, c, mid};
	}

	return tree;
}();

constexpr int ChunkSide = 16; // Half-cell grid, including the center of each ADT cell.
constexpr int ClusterSide = TerrainGeometry::ClusterSize * ChunkSide + 1;
constexpr auto GridOffsets = [] {
	std::array<int, 145> result {};

	for (int i = 0; i < 145; ++i) {
		const int column = i % 17;
		const bool center = column >= 9;
		result[i] = (2 * (i / 17) + center) * ClusterSide + (2 * (column - (center ? 9 : 0)) + center);
	}

	return result;
}();

// Each original ADT triangle lies inside one of the binary-tree faces. The maximum
// displacement from that face occurs at an original vertex, including on its edges.
struct HeightProbe {
	std::uint8_t vertex;
	float b, c;
};

const auto& height_probes() {
	static const auto probes = [] {
		std::array<std::vector<HeightProbe>, 254> result;
		const auto cross = [](int x, int y, int u, int v) { return x * v - y * u; };

		for (std::size_t i = 0; i < result.size(); ++i) {
			const auto [a, b, c] = ChunkTree[i];
			const auto x = [](int index) { return GridOffsets[index] % ClusterSide; };
			const auto y = [](int index) { return GridOffsets[index] / ClusterSide; };
			const int bx = x(b) - x(a), by = y(b) - y(a), cx = x(c) - x(a), cy = y(c) - y(a);
			const int area = cross(bx, by, cx, cy);

			for (int j = 0; j < static_cast<int>(GridOffsets.size()); ++j) {
				if (j == a || j == b || j == c) {
					continue;
				}

				const int dx = x(j) - x(a), dy = y(j) - y(a);
				const float u = static_cast<float>(cross(dx, dy, cx, cy)) / area;
				const float v = static_cast<float>(cross(bx, by, dx, dy)) / area;

				if (u >= 0 && v >= 0 && u + v <= 1) {
					result[i].push_back({static_cast<std::uint8_t>(j), u, v});
				}
			}
		}

		return result;
	}();
	return probes;
}

void append_cluster_detail(std::span<std::vector<std::uint16_t>*> output, std::span<const MeshVertex> vertices,
	const Adt& adt, std::size_t clusterX, std::size_t clusterY) {
	struct Chunk {
		std::uint16_t base;
		int grid;
		bool holes;
	};

	std::array<Chunk, TerrainGeometry::ClusterSize * TerrainGeometry::ClusterSize> chunks {};
	std::array<float, ClusterSide * ClusterSide> errors {};

	for (int y = 0; y < static_cast<int>(TerrainGeometry::ClusterSize); ++y) {
		for (int x = 0; x < static_cast<int>(TerrainGeometry::ClusterSize); ++x) {
			const auto cx = clusterX * TerrainGeometry::ClusterSize + x;
			const auto cy = clusterY * TerrainGeometry::ClusterSize + y;
			chunks[y * TerrainGeometry::ClusterSize + x] =
				{static_cast<std::uint16_t>((cy * Adt::Size + cx) * 145), (y * ClusterSide + x) * ChunkSide,
					adt.holes(cx, cy) != 0};
		}
	}

	// The two sides of each interior edge share an error. Process a full depth
	// across the cluster before propagating those errors to the parent diamonds.
	for (int end = 254; end > 0;) {
		const int first = (end - 2) / 2;

		for (const auto& chunk : chunks) {
			const auto v = vertices.subspan(chunk.base, 145);

			for (int i = first; i < end; ++i) {
				const auto [a, b, c] = ChunkTree[i];
				const int mid = (a + b) / 2;
				const int pos = chunk.grid + GridOffsets[mid];
				const float za = v[a].position.z;
				const float zb = v[b].position.z - za, zc = v[c].position.z - za;
				const bool boundary = pos / ClusterSide == 0 || pos / ClusterSide == ClusterSide - 1 ||
					pos % ClusterSide == 0 || pos % ClusterSide == ClusterSide - 1;

				if (chunk.holes || (boundary && v[mid].position.z != za + zb * 0.5F)) {
					errors[pos] = std::numeric_limits<float>::infinity();
					continue;
				}

				float error = i < 126 ? std::max(errors[chunk.grid + GridOffsets[(a + c) / 2]],
											errors[chunk.grid + GridOffsets[(b + c) / 2]]) :
										0.0F;

				if (error <= TerrainGeometry::HeightErrors.back()) {
					for (const auto& probe : height_probes()[i]) {
						error = std::max(error,
							std::abs((v[probe.vertex].position.z - za) - (zb * probe.b + zc * probe.c)));
					}
				}

				errors[pos] = std::max(errors[pos], error);
			}
		}

		end = first;
	}

	for (std::size_t lod = 0; lod < output.size(); ++lod) {
		auto& indices = *output[lod];

		for (const auto& chunk : chunks) {
			if (chunk.holes) {
				continue;
			}

			const auto emit = [&](auto& recurse, int i) -> void {
				const auto [a, b, c] = ChunkTree[i];

				if (i < 254 && errors[chunk.grid + GridOffsets[(a + b) / 2]] > TerrainGeometry::HeightErrors[lod]) {
					recurse(recurse, i * 2 + 2);
					recurse(recurse, i * 2 + 3);
				} else {
					indices.insert(indices.end(),
						{static_cast<std::uint16_t>(chunk.base + b), static_cast<std::uint16_t>(chunk.base + a),
							static_cast<std::uint16_t>(chunk.base + c)});
				}
			};
			emit(emit, 0);
			emit(emit, 1);
		}
	}
}
}

TerrainGeometry::TerrainGeometry(const Adt& adt, const TerrainPayload& payload) {
	this->terrainVertices.resize(VertexCount);
	constexpr float highest = std::numeric_limits<float>::max();
	constexpr float lowest = std::numeric_limits<float>::lowest();
	this->clusterBounds.fill(
		RenderClusterBounds {.minimum = {highest, highest, highest}, .maximum = {lowest, lowest, lowest}});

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
			this->append_vertices(adt, x, y, payload);
			const std::size_t cluster = (y / ClusterSize) * ClustersPerAxis + x / ClusterSize;

			const auto holes = adt.holes(x, y);

			if (this->hasHoles[cluster]) {
				append_indices(this->terrainIndices[cluster], chunk, holes);
			}

			if (holes != 0) {
				for (auto& level : distantIndices) {
					append_indices(level[cluster], chunk, holes);
				}
			}
		}
	}

	for (std::size_t y = 0; y < ClustersPerAxis; ++y) {
		for (std::size_t x = 0; x < ClustersPerAxis; ++x) {
			const auto cluster = y * ClustersPerAxis + x;
			std::array<std::vector<std::uint16_t>*, LevelCount - 1> levels;

			for (std::size_t i = 0; i < levels.size(); ++i) {
				levels[i] = &distantIndices[i][cluster];
			}

			append_cluster_detail(levels, vertices(), adt, x, y);
		}
	}
}

const std::array<std::uint8_t, 4>& TerrainGeometry::chunk_textures(const std::size_t chunk) const {
	if (chunk >= Adt::ChunkCount) {
		throw std::out_of_range("Terrain chunk index is outside the tile");
	}

	return this->terrainVertices[chunk * VerticesPerChunk].textures;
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
	if (level) {
		return distantIndices.at(level - 1).at(cluster);
	}

	const auto& indices = this->hasHoles.at(cluster) ? this->terrainIndices : regular_indices();
	return indices[cluster];
}

const TerrainGeometry::ClusterIndices& TerrainGeometry::regular_indices() {
	static const auto indices = [] {
		ClusterIndices result;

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
	const TerrainPayload& payload) {
	const float baseX = adt.position_x(chunkX, chunkY);
	const float baseY = adt.position_y(chunkX, chunkY);
	const std::size_t layerCount = adt.layer_count(chunkX, chunkY);
	static_assert(Adt::ChunkCount <= 256 && Adt::MaximumLayers <= 4 && Adt::Size <= 16);
	const auto alpha = payload.alpha_region(chunkX, chunkY);
	const std::uint32_t material = alpha.layer | (static_cast<std::uint32_t>(alpha.channel) << 18) |
		(static_cast<std::uint32_t>(payload.weighted_alpha()) << 20) |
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
	auto& bounds = this->clusterBounds[(chunkY / ClusterSize) * ClustersPerAxis + chunkX / ClusterSize];
	// ADT rows alternate nine corner vertices and eight cell centers.
	constexpr auto rowStride = CellsPerChunk * 2 + 1;

	for (std::size_t vertex = 0; vertex < VerticesPerChunk; ++vertex) {
		const auto row = vertex / rowStride;
		const auto slot = vertex % rowStride;
		const bool center = slot > CellsPerChunk;
		const auto column = center ? slot - CellsPerChunk - 1 : slot;
		const float halfCell = center ? HalfCellSize : 0.0F;
		const float uvOffset = center ? 0.5F : 0.0F;
		const auto normal = adt.normal(chunkX, chunkY, vertex);
		const Vector3 position {
			baseX - static_cast<float>(row) * CellSize - halfCell,
			baseY - static_cast<float>(column) * CellSize - halfCell, adt.height(chunkX, chunkY, vertex)
		};
		this->terrainVertices[firstVertex + vertex] = MeshVertex {
			.position = position,
			.normal = {normal[0], normal[1], normal[2], 0},
			.textureCoordinates = {(column + uvOffset) / CellsPerChunk, (row + uvOffset) / CellsPerChunk},
			.textures = textures,
			.material = material
		};
		bounds.expand(position, position);
	}
}

void TerrainGeometry::append_indices(std::vector<std::uint16_t>& indices, const std::size_t chunk,
	const std::uint32_t holes) {
	const auto chunkOffset = static_cast<std::uint16_t>(chunk * VerticesPerChunk);

	for (std::size_t row = 0; row < CellsPerChunk; ++row) {
		for (std::size_t column = 0; column < CellsPerChunk; ++column) {
			const auto hole = (row / 2) * 4 + column / 2;

			if ((holes & (1U << hole)) == 0) {
				append_cell(indices, chunkOffset, row, column);
			}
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

}
