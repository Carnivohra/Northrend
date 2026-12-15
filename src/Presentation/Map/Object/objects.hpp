#pragma once

#include "Presentation/Material/cache.hpp"
#include "Presentation/Map/Object/instance.hpp"
#include "Presentation/Map/Object/resource.hpp"
#include "Presentation/Map/Object/tile.hpp"
#include "World/Map/Tile/grid.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <unordered_map>

namespace Northrend {

struct Camera;
class MapTile;
class MapVisibility;
class MaterialHandleAllocator;
class MeshHandleAllocator;
class MapObjectAsset;
class PresentationTextureCache;
class Renderer;
class RenderScene;

class PresentationMapObjects final {
public:
	void load(std::size_t x, std::size_t y, const MapTile& tile);
	void unload(std::size_t x, std::size_t y, MeshHandleAllocator& meshAllocator,
		MaterialHandleAllocator& materialAllocator, PresentationTextureCache& textures, Renderer& renderer,
		RenderScene& scene, MapVisibility& tiles);
	void clear(MeshHandleAllocator& meshAllocator, MaterialHandleAllocator& materialAllocator,
		PresentationTextureCache& textures, Renderer& renderer, RenderScene& scene, MapVisibility& tiles);
	[[nodiscard]] bool prepare(std::size_t x, std::size_t y, const MapTile& tile, std::size_t& budget,
		MeshHandleAllocator& meshAllocator, MaterialHandleAllocator& materialAllocator,
		PresentationTextureCache& textures, Renderer& renderer, RenderScene& scene, MapVisibility& tiles);
	void update(const Camera& camera, int width, int height, Renderer& renderer, RenderScene& scene,
		const MapVisibility& tiles);
#ifdef NORTHREND_GPU_PROFILING
	void profile() const;
#endif

private:
	void update_visibility(const Camera& camera, int width, int height, RenderScene& scene, const MapVisibility& tiles);

	[[nodiscard]] static constexpr std::size_t index(const std::size_t x, const std::size_t y) noexcept {
		return y * TileGrid::Size + x;
	}

	[[nodiscard]] bool retain(const std::shared_ptr<const MapObjectAsset>& model, PresentationTextureCache& textures,
		Renderer& renderer);
	void release(const std::shared_ptr<const MapObjectAsset>& model, MeshHandleAllocator& meshAllocator,
		MaterialHandleAllocator& materialAllocator, PresentationTextureCache& textures, Renderer& renderer);

	PresentationDoodads doodads;
	std::vector<ResidentMapObject*> worldInstances;
	PresentationMaterialCache materials;
	ResidentMapObjects residents;
	std::array<PresentationMapObjectTile, TileGrid::TileCount> tiles {};
	std::unordered_map<const MapObjectAsset*, std::unique_ptr<PresentationMapObjectResource>> resources;
	std::uint64_t occlusionVersion = 0;
	std::uint64_t cameraRevision = 0;
	std::size_t visibleInstances = 0;
	std::size_t visibleSections = 0;
	int viewportWidth = 0;
	int viewportHeight = 0;
	bool visibilityDirty = true;
};

}
