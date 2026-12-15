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
			const auto region = payload.alpha_region(chunkX, chunkY);

			TextureBlendData::Cell& blendCell = blendCells[chunk];
			const auto& chunkTextures = geometry.chunk_textures(chunk);
			blendCell.alphaLayer = region.layer;
			blendCell.alphaChannel = region.channel;
			blendCell.weightedAlpha = payload.weighted_alpha();
			blendCell.layerCount = static_cast<std::uint32_t>(layerCount);

			for (std::size_t layer = 0; layer < chunkTextures.size(); ++layer) {
				if (chunkTextures[layer] >= materialTextures.size()) {
					throw std::runtime_error("Terrain chunk references an invalid texture");
				}

				blendCell.textures[layer] = chunkTextures[layer];
			}
		}
	}

	auto tileBounds = geometry.bounds(0);
	auto& clusterBounds = this->clusterBounds[tileIndex];

	for (std::size_t cluster = 0; cluster < clusterBounds.size(); ++cluster) {
		clusterBounds[cluster] = geometry.bounds(cluster);
		const auto& [lo, hi] = clusterBounds[cluster];
		tileBounds.expand(lo, hi);
	}

	std::array<MeshLevel, TerrainGeometry::ClusterCount * TerrainGeometry::LevelCount> levels;

	for (std::size_t cluster = 0; cluster < TerrainGeometry::ClusterCount; ++cluster) {
		for (std::size_t level = 0; level < TerrainGeometry::LevelCount; ++level) {
			const auto indices = geometry.indices(cluster, level);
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
	const MeshData data(std::as_bytes(geometry.vertices()), levels, TerrainGeometry::LevelCount,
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

		for (std::size_t c = 0; c < TerrainGeometry::ClusterCount; ++c) {
			this->clusters[tileIndex][c] = scene.add_cluster(geometry.bounds(c));
		}
	} catch (...) {
		for (auto& cluster : this->clusters[tileIndex]) {
			if (cluster) {
				scene.registry().destroy(cluster);
			}

			cluster = {};
		}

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
	this->visibility[tileIndex] = 0;
	selectedLevels[tileIndex] = {};
	selectedShading[tileIndex] = {};
	tiles.add(tileIndex, tileBounds.minimum, tileBounds.maximum);
	this->activate(tileIndex);
	this->visibilityDirty = true;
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

	this->visibilityDirty = true;
}

void PresentationTerrain::update(const Camera& camera, const int width, const int height, Renderer& renderer,
	RenderScene& scene, const MapVisibility& tiles) {
	if (width <= 0 || height <= 0 ||
		(!this->visibilityDirty && this->occlusionVersion == scene.occlusion.version() &&
			camera.revision == this->cameraRevision && width == this->viewportWidth &&
			height == this->viewportHeight)) {
		return;
	}

#ifdef NORTHREND_GPU_PROFILING
	static Timing cullingTiming;
	const auto cullingStart = std::chrono::steady_clock::now();
#endif

	const Frustum& frustum = tiles.frustum();
	const auto forward = camera.forward();
	const float horizon = camera.fogEnd + 1.0F;
	const float focalLength = 0.5F * height / std::tan(camera.verticalFieldOfView * 0.5F);
	bool blendsPending = false;
#ifdef NORTHREND_GPU_PROFILING
	std::size_t hiddenClusters = 0;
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

		auto levels = selectedLevels[tile];
		auto shading = selectedShading[tile];
		std::uint16_t visibility = 0;
		const auto planes = tiles.planes(tile);

		if (planes == 0) {
			static_assert(TerrainGeometry::ClusterCount == std::numeric_limits<std::uint16_t>::digits);
			visibility = std::numeric_limits<std::uint16_t>::max();
		} else if (planes != Frustum::Outside) {
			for (std::size_t cluster = 0; cluster < TerrainGeometry::ClusterCount; ++cluster) {
				const auto& [lo, hi] = this->clusterBounds[tile][cluster];

				if (frustum.intersects(lo, hi, planes)) {
					visibility |= static_cast<std::uint16_t>(1U << cluster);
				}
			}
		}

		for (auto mask = visibility; mask; mask &= mask - 1) {
			const auto c = std::countr_zero(mask);

			if (scene.occlusion.contains(this->clusters[tile][c].id())) {
				visibility &= ~(1U << c);
#ifdef NORTHREND_GPU_PROFILING
				++hiddenClusters;
#endif
				continue;
			}

			const auto& bounds = this->clusterBounds[tile][c];
			const float depth = bounds.nearest_depth(camera.position, forward);
			const float distanceSquared = bounds.squared_distance(camera.position);
			shading[c] = camera.fogEnabled && distanceSquared >= horizon * horizon ? TerrainShading::horizon :
				distanceSquared >= 1051.0F * 1051.0F							   ? TerrainShading::baked :
																					 TerrainShading::layered;
			const auto previous = levels[c];
			levels[c] = 0;

			for (std::size_t lod = 1; lod < TerrainGeometry::LevelCount; ++lod) {
				const float pixels = previous >= lod ? 0.8F : 0.65F;

				if (TerrainGeometry::HeightErrors[lod - 1] * focalLength < depth * pixels) {
					levels[c] = static_cast<std::uint8_t>(lod);
				}
			}
		}

#ifdef NORTHREND_GPU_PROFILING
		visibleTiles += visibility != 0;
		visibleClusters += std::popcount(visibility);
#endif

		if (visibility != this->visibility[tile] || levels != selectedLevels[tile] ||
			shading != selectedShading[tile]) {
			const bool modified = scene.registry().modify<RenderSections>(this->entities[tile],
				[&](RenderSections& sections) {
					sections.visibility = visibility;
					sections.levels = levels;
					sections.shading = shading;
				});

			if (!modified) {
				throw std::runtime_error("Terrain render sections are missing");
			}
		}

		this->visibility[tile] = visibility;
		selectedLevels[tile] = levels;
		selectedShading[tile] = shading;
	}

	this->occlusionVersion = scene.occlusion.version();
	this->cameraRevision = camera.revision;
	this->viewportWidth = width;
	this->viewportHeight = height;
	this->visibilityDirty = blendsPending;

#ifdef NORTHREND_GPU_PROFILING
	const auto cullingEnd = std::chrono::steady_clock::now();
	const double milliseconds = std::chrono::duration<double, std::milli>(cullingEnd - cullingStart).count();

	if (const auto summary = cullingTiming.record(milliseconds)) {
		Timing::write("CPU terrain culling", *summary);
	}

	static Interval terrainInterval;

	if (terrainInterval.elapsed()) {
		Log::info("Terrain: active_tiles=", this->activeCount, " visible_tiles=", visibleTiles,
			" visible_clusters=", visibleClusters, " pending_blends=", pendingBlends,
			" occluded_clusters=", hiddenClusters);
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
		scene.invalidate_occlusion();

		for (auto cluster : this->clusters[tile]) {
			scene.registry().destroy(cluster);
		}

		this->clusters[tile] = {};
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
	this->visibilityDirty = true;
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

}
