#include "Presentation/Map/Terrain/terrain.hpp"

#include "Presentation/Map/visibility.hpp"
#include "Presentation/Texture/cache.hpp"
#include "Render/camera.hpp"
#include "Render/frustum.hpp"
#include "Render/Material/allocator.hpp"
#include "Render/Material/data.hpp"
#include "Render/Mesh/allocator.hpp"
#include "Render/Mesh/data.hpp"
#include "Render/Mesh/level.hpp"
#include "Render/renderer.hpp"
#include "Render/scene.hpp"
#include "Render/sections.hpp"
#include "Render/Texture/blend.hpp"
#include "Render/Texture/data.hpp"
#include "Render/Texture/format.hpp"
#include "World/Map/Terrain/geometry.hpp"
#include "World/Map/Terrain/material.hpp"
#include "World/Map/Terrain/payload.hpp"
#include "World/Map/Tile/tile.hpp"

#ifdef NORTHREND_GPU_PROFILING
#include "Debug/interval.hpp"
#include "Debug/log.hpp"
#include "Debug/timing.hpp"

#include <chrono>
#endif

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace Northrend {

static_assert(TerrainGeometry::ClusterCount == RenderSections::Count);
static_assert(TileGrid::TileCount <= std::numeric_limits<std::uint16_t>::max());

void PresentationTerrain::load(const std::size_t x, const std::size_t y, const MapTile& tile,
	const TerrainPayload& payload, MeshHandleAllocator& meshAllocator, MaterialHandleAllocator& materialAllocator,
	PresentationTextureCache& textures, Renderer& renderer, RenderScene& scene, MapVisibility& tiles) {
	if (x >= TileGrid::Size || y >= TileGrid::Size) {
		throw std::out_of_range("Presentation terrain coordinate is outside the map");
	}

	const std::size_t tileIndex = index(x, y);
	this->release(tileIndex, meshAllocator, materialAllocator, textures, renderer, scene, tiles);

	const TerrainGeometry& geometry = tile.terrain();
	const TerrainMaterial& material = tile.material();

	if (material.texture_count() == 0) {
		return;
	}

	const auto vertices = geometry.vertices();
	std::vector<TextureHandle> materialTextures;
	materialTextures.reserve(material.texture_count());

	for (std::size_t texture = 0; texture < material.texture_count(); ++texture) {
		const TextureHandle handle = textures.find(material.texture(texture));

		if (!handle) {
			throw std::runtime_error("Terrain texture is missing from the presentation cache");
		}

		materialTextures.push_back(handle);
	}

	if (materialTextures.size() > 64) {
		throw std::overflow_error("Terrain material exceeds the descriptor capacity");
	}

	std::array<TextureBlendData::Cell, Adt::ChunkCount> blendCells;

	for (std::size_t chunkY = 0; chunkY < Adt::Size; ++chunkY) {
		for (std::size_t chunkX = 0; chunkX < Adt::Size; ++chunkX) {
			const std::size_t chunk = chunkY * Adt::Size + chunkX;
			const std::size_t layerCount = std::max(material.layer_count(chunkX, chunkY), std::size_t {1});
			const std::uint32_t alphaLayer = payload.alpha_layer(chunkX, chunkY);

			TextureBlendData::Cell& blendCell = blendCells[chunk];
			const auto& chunkTextures = geometry.chunk_textures(chunk);
			blendCell.alphaLayer = alphaLayer;
			blendCell.layerCount = static_cast<std::uint32_t>(layerCount);

			for (std::size_t layer = 0; layer < chunkTextures.size(); ++layer) {
				if (chunkTextures[layer] >= materialTextures.size()) {
					throw std::runtime_error("Terrain chunk references an invalid texture");
				}

				blendCell.textures[layer] = chunkTextures[layer];
			}
		}
	}

	Vector3 minimum = geometry.bounds(0).minimum;
	Vector3 maximum = geometry.bounds(0).maximum;
	std::array<Vector3, TerrainGeometry::ClusterCount> clusterMinimums;
	std::array<Vector3, TerrainGeometry::ClusterCount> clusterMaximums;
	for (std::size_t cluster = 0; cluster < TerrainGeometry::ClusterCount; ++cluster) {
		const auto& bounds = geometry.bounds(cluster);
		clusterMinimums[cluster] = bounds.minimum;
		clusterMaximums[cluster] = bounds.maximum;
		minimum.x = std::min(minimum.x, bounds.minimum.x);
		minimum.y = std::min(minimum.y, bounds.minimum.y);
		minimum.z = std::min(minimum.z, bounds.minimum.z);
		maximum.x = std::max(maximum.x, bounds.maximum.x);
		maximum.y = std::max(maximum.y, bounds.maximum.y);
		maximum.z = std::max(maximum.z, bounds.maximum.z);
	}

	std::array<MeshLevel, TerrainGeometry::ClusterCount * TerrainGeometry::LevelCount> levels;

	for (std::size_t cluster = 0; cluster < TerrainGeometry::ClusterCount; ++cluster) {
		for (std::size_t level = 0; level < TerrainGeometry::LevelCount; ++level) {
			const std::span<const std::uint16_t> indices = geometry.indices(cluster, level);
			levels[cluster * TerrainGeometry::LevelCount + level] =
				MeshLevel {.indices = std::as_bytes(indices), .indexCount = static_cast<std::uint32_t>(indices.size())};
		}
	}

	std::array<std::span<const std::byte>, TerrainPayload::MaximumMipCount> alphaMips;

	for (std::size_t mip = 0; mip < payload.alpha_mip_count(); ++mip) {
		alphaMips[mip] = payload.alpha_mip(mip);
	}

	const TextureData alphaData(TextureFormat::rgba8Unorm, Adt::AlphaSize, Adt::AlphaSize,
		static_cast<std::uint32_t>(payload.alpha_layer_count()),
		std::span<const std::span<const std::byte>>(alphaMips.data(), payload.alpha_mip_count()));
	const MeshData data(std::as_bytes(std::span<const MeshVertex>(vertices)), levels, TerrainGeometry::LevelCount,
		MeshIndexType::unsigned16, geometry.regular_topology());
	MaterialHandle renderMaterial;
	MeshHandle mesh;
	TextureHandle alphaTexture;
	TextureHandle blendedTexture;
	Entity entity;
	bool materialStored = false;
	bool meshStored = false;

	try {
		renderMaterial = materialAllocator.allocate();
		mesh = meshAllocator.allocate();
		alphaTexture = textures.store(alphaData, renderer);
		const TextureBlendData blendData(materialTextures, alphaTexture, blendCells, Adt::Size, Adt::Size,
			Adt::AlphaSize / 2, 8.0F);
		blendedTexture = textures.store(blendData, renderer);
		renderer.store_material(renderMaterial, MaterialData(materialTextures, alphaTexture, blendedTexture));
		materialStored = true;
		renderer.store_mesh(mesh, data);
		meshStored = true;
		entity = scene.registry().create();
		scene.registry().emplace<RenderSections>(entity,
			RenderSections {.mesh = mesh, .material = renderMaterial, .visibility = 0});
	} catch (...) {
		if (entity) {
			scene.registry().destroy(entity);
		}

		if (meshStored) {
			renderer.remove_mesh(mesh);
		}

		if (blendedTexture) {
			textures.remove(blendedTexture, renderer);
		}

		if (materialStored) {
			renderer.remove_material(renderMaterial);
		}

		if (alphaTexture) {
			textures.remove(alphaTexture, renderer);
		}

		if (mesh) {
			meshAllocator.release(mesh);
		}

		if (renderMaterial) {
			materialAllocator.release(renderMaterial);
		}

		throw;
	}

	this->meshes[tileIndex] = mesh;
	this->materials[tileIndex] = renderMaterial;
	this->alphaTextures[tileIndex] = alphaTexture;
	this->blendedTextures[tileIndex] = blendedTexture;
	this->blendedReady[tileIndex] = false;
	this->entities[tileIndex] = entity;
	this->minimums[tileIndex] = minimum;
	this->maximums[tileIndex] = maximum;
	this->clusterMinimums[tileIndex] = clusterMinimums;
	this->clusterMaximums[tileIndex] = clusterMaximums;
	this->selectedLevels[tileIndex].fill(0);
	this->visibility[tileIndex] = 0;
	tiles.add(tileIndex, minimum, maximum);
	this->activate(tileIndex);
	this->levelsDirty = true;
}

void PresentationTerrain::unload(const std::size_t x, const std::size_t y, MeshHandleAllocator& meshAllocator,
	MaterialHandleAllocator& materialAllocator, PresentationTextureCache& textures, Renderer& renderer,
	RenderScene& scene, MapVisibility& tiles) {
	if (x >= TileGrid::Size || y >= TileGrid::Size) {
		return;
	}

	this->release(index(x, y), meshAllocator, materialAllocator, textures, renderer, scene, tiles);
}

void PresentationTerrain::clear(MeshHandleAllocator& meshAllocator, MaterialHandleAllocator& materialAllocator,
	PresentationTextureCache& textures, Renderer& renderer, RenderScene& scene, MapVisibility& tiles) {
	while (this->activeCount != 0) {
		this->release(this->activeTiles[this->activeCount - 1], meshAllocator, materialAllocator, textures, renderer,
			scene, tiles);
	}

	this->levelsDirty = true;
}

void PresentationTerrain::update(const Camera& camera, const int width, const int height, Renderer& renderer,
	RenderScene& scene, const MapVisibility& tiles) {
	if (width <= 0 || height <= 0 ||
		(!this->levelsDirty && camera.revision == this->cameraRevision && width == this->viewportWidth &&
			height == this->viewportHeight)) {
		return;
	}

#ifdef NORTHREND_GPU_PROFILING
	static Timing cullingTiming;
	const auto cullingStart = std::chrono::steady_clock::now();
#endif

	const Frustum& frustum = tiles.frustum();
	const float tangent = std::tan(camera.verticalFieldOfView * 0.5F);
	const float projection = tangent > 0.0F ? 0.5F * static_cast<float>(height) / tangent :
											  std::numeric_limits<float>::infinity();
	const float nearPlane = std::max(camera.nearPlane, 0.001F);
	bool blendsPending = false;
#ifdef NORTHREND_GPU_PROFILING
	std::size_t visibleTiles = 0;
	std::size_t visibleClusters = 0;
	std::size_t pendingBlends = 0;
#endif

	for (std::size_t active = 0; active < this->activeCount; ++active) {
		const std::size_t tile = this->activeTiles[active];

		if (!this->blendedReady[tile]) {
			this->blendedReady[tile] = renderer.texture_ready(this->blendedTextures[tile]);

			if (!this->blendedReady[tile]) {
				blendsPending = true;
#ifdef NORTHREND_GPU_PROFILING
				++pendingBlends;
#endif
				continue;
			}
		}

		std::uint16_t visibility = 0;
		const auto planes = tiles.planes(tile);

		if (planes == 0) {
			static_assert(TerrainGeometry::ClusterCount == std::numeric_limits<std::uint16_t>::digits);
			visibility = std::numeric_limits<std::uint16_t>::max();
		} else if (planes != Frustum::Outside) {
			for (std::size_t cluster = 0; cluster < TerrainGeometry::ClusterCount; ++cluster) {
				if (frustum.intersects(this->clusterMinimums[tile][cluster], this->clusterMaximums[tile][cluster],
						planes)) {
					visibility |= static_cast<std::uint16_t>(1U << cluster);
				}
			}
		}

		auto levels = this->selectedLevels[tile];
		if (visibility != 0) {
			// Keep the original tile-sized LOD reference while measuring distance to each visible cluster.
			const auto& low = this->minimums[tile];
			const auto& high = this->maximums[tile];
			const Vector3 extent {high.x - low.x, high.y - low.y, high.z - low.z};
			const float scale = (extent.x * extent.x + extent.y * extent.y + extent.z * extent.z) * projection *
				projection;
			for (auto mask = visibility; mask != 0; mask &= mask - 1) {
				const auto cluster = std::countr_zero(mask);
				const auto& low = this->clusterMinimums[tile][cluster];
				const auto& high = this->clusterMaximums[tile][cluster];
				const auto& eye = camera.position;
				const float dx = eye.x - std::clamp(eye.x, low.x, high.x);
				const float dy = eye.y - std::clamp(eye.y, low.y, high.y);
				const float dz = eye.z - std::clamp(eye.z, low.z, high.z);
				const float distanceSquared = std::max(dx * dx + dy * dy + dz * dz, nearPlane * nearPlane);
				const auto prior = (this->visibility[tile] & (1U << cluster)) ? levels[cluster] : UnsetLevel;
				levels[cluster] = select_level(scale / distanceSquared, prior);
			}
		}
#ifdef NORTHREND_GPU_PROFILING
		visibleTiles += visibility != 0;
		visibleClusters += std::popcount(visibility);
#endif
		if (visibility != this->visibility[tile] || levels != this->selectedLevels[tile]) {
			const bool modified = scene.registry().modify<RenderSections>(this->entities[tile],
				[visibility, &levels](RenderSections& sections) {
					sections.visibility = visibility;
					sections.levels = levels;
				});

			if (!modified) {
				throw std::runtime_error("Terrain render sections are missing");
			}
		}

		this->visibility[tile] = visibility;
		this->selectedLevels[tile] = levels;
	}

	this->cameraRevision = camera.revision;
	this->viewportWidth = width;
	this->viewportHeight = height;
	this->levelsDirty = blendsPending;

#ifdef NORTHREND_GPU_PROFILING
	const auto cullingEnd = std::chrono::steady_clock::now();
	const double milliseconds = std::chrono::duration<double, std::milli>(cullingEnd - cullingStart).count();

	if (const auto summary = cullingTiming.record(milliseconds)) {
		Timing::write("CPU terrain culling", *summary);
	}

	static Interval terrainInterval;

	if (terrainInterval.elapsed()) {
		Log::info("Terrain: active_tiles=", this->activeCount, " visible_tiles=", visibleTiles,
			" visible_clusters=", visibleClusters, " pending_blends=", pendingBlends);
	}
#endif
}

void PresentationTerrain::release(const std::size_t tile, MeshHandleAllocator& meshAllocator,
	MaterialHandleAllocator& materialAllocator, PresentationTextureCache& textures, Renderer& renderer,
	RenderScene& scene, MapVisibility& tiles) {
	const MeshHandle mesh = this->meshes[tile];
	const MaterialHandle material = this->materials[tile];
	const TextureHandle alphaTexture = this->alphaTextures[tile];
	const TextureHandle blendedTexture = this->blendedTextures[tile];

	if (this->entities[tile]) {
		scene.registry().destroy(this->entities[tile]);
		tiles.remove(tile);
	}

	this->entities[tile] = {};

	if (blendedTexture) {
		textures.remove(blendedTexture, renderer);
		this->blendedTextures[tile] = {};
	}

	if (mesh) {
		renderer.remove_mesh(mesh);
		meshAllocator.release(mesh);
		this->meshes[tile] = {};
	}

	if (material) {
		renderer.remove_material(material);
		materialAllocator.release(material);
		this->materials[tile] = {};
	}

	if (alphaTexture) {
		textures.remove(alphaTexture, renderer);
		this->alphaTextures[tile] = {};
	}

	this->blendedReady[tile] = false;
	this->visibility[tile] = 0;
	this->deactivate(tile);
	this->levelsDirty = true;
}

void PresentationTerrain::activate(const std::size_t tile) noexcept {
	if (this->activePositions[tile] != 0) {
		return;
	}

	this->activeTiles[this->activeCount] = static_cast<std::uint16_t>(tile);
	++this->activeCount;
	this->activePositions[tile] = static_cast<std::uint16_t>(this->activeCount);
}

void PresentationTerrain::deactivate(const std::size_t tile) noexcept {
	const std::size_t encodedPosition = this->activePositions[tile];

	if (encodedPosition == 0) {
		return;
	}

	const std::size_t position = encodedPosition - 1;
	const std::size_t lastTile = this->activeTiles[this->activeCount - 1];
	this->activeTiles[position] = lastTile;
	this->activePositions[lastTile] = static_cast<std::uint16_t>(position + 1);
	--this->activeCount;
	this->activePositions[tile] = 0;
}

std::uint8_t PresentationTerrain::select_level(const float projectedSizeSquared, const std::uint8_t current) noexcept {
	static constexpr std::array<float, TerrainGeometry::LevelCount - 1> Thresholds {512.0F * 512.0F, 48.0F * 48.0F};
	static constexpr float CoarserHysteresis = 0.85F * 0.85F;
	static constexpr float FinerHysteresis = 1.15F * 1.15F;

	if (current >= TerrainGeometry::LevelCount) {
		std::uint8_t level = 0;

		while (level < Thresholds.size() && projectedSizeSquared < Thresholds[level]) {
			++level;
		}

		return level;
	}

	std::uint8_t level = current;

	while (level < Thresholds.size() && projectedSizeSquared < Thresholds[level] * CoarserHysteresis) {
		++level;
	}

	while (level > 0 && projectedSizeSquared > Thresholds[level - 1] * FinerHysteresis) {
		--level;
	}

	return level;
}
}
