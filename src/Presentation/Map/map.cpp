#include "Presentation/Map/map.hpp"

#include "Presentation/exchange.hpp"
#include "Presentation/Texture/cache.hpp"
#include "Render/renderer.hpp"
#include "Render/scene.hpp"
#include "World/Map/Terrain/material.hpp"
#include "World/Map/Tile/change.hpp"
#include "World/Map/Tile/tile.hpp"

#ifdef NORTHREND_GPU_PROFILING
#include "Debug/timing.hpp"

#include <chrono>
#endif

#include <algorithm>
#include <utility>

namespace Northrend {

void PresentationMap::apply(TileChange change, MeshHandleAllocator& meshAllocator,
	MaterialHandleAllocator& materialAllocator, PresentationTextureCache& textures, Renderer& renderer,
	RenderScene& scene) {
	if (change.kind() == TileChange::Kind::reset) {
		this->reset(change.generation(), meshAllocator, materialAllocator, textures, renderer, scene);
		return;
	}

	if (change.generation() != this->currentGeneration || change.x() >= TileGrid::Size ||
		change.y() >= TileGrid::Size) {
		return;
	}

	const std::size_t x = change.x();
	const std::size_t y = change.y();
	const std::size_t tile = index(x, y);

	if (change.kind() == TileChange::Kind::unloaded) {
		if (this->tiles[tile]) {
			this->terrain.unload(x, y, meshAllocator, materialAllocator, textures, renderer, scene, this->visibility);
			this->objects.unload(x, y, meshAllocator, materialAllocator, textures, renderer, scene, this->visibility);
			release_textures(*this->tiles[tile], textures, renderer);
		}

		this->tiles[tile].reset();
		this->payloads[tile].reset();
		std::erase(this->pending, tile);
		std::erase(this->objectPending, tile);
		return;
	}

	std::shared_ptr<const MapTile> mapTile = std::move(change).tile();
	std::unique_ptr<TerrainPayload> payload = std::move(change).payload();

	if (!mapTile || !payload) {
		return;
	}

	if (this->tiles[tile]) {
		this->terrain.unload(x, y, meshAllocator, materialAllocator, textures, renderer, scene, this->visibility);
		this->objects.unload(x, y, meshAllocator, materialAllocator, textures, renderer, scene, this->visibility);
		release_textures(*this->tiles[tile], textures, renderer);
	}

	retain_textures(*mapTile, textures, renderer);
	this->tiles[tile] = std::move(mapTile);
	this->payloads[tile] = std::move(payload);
	const auto queue = [tile](auto& list, const bool needed) {
		const auto at = std::ranges::lower_bound(list, tile);

		if (at != list.end() && *at == tile) {
			if (!needed) {
				list.erase(at);
			}
		} else if (needed) {
			list.insert(at, tile);
		}
	};
	queue(this->pending, true);
	this->objects.load(x, y, *this->tiles[tile]);
	queue(this->objectPending, !this->tiles[tile]->objects().empty());
}

void PresentationMap::focus(const Vector3& position, const std::size_t radius, PresentationExchange& exchange) {
	const TileFocus focus = TileFocus::from_world(position.x, position.y, radius);

	if (this->tileFocus && *this->tileFocus == focus) {
		return;
	}

	if (exchange.publish(focus)) {
		this->tileFocus = focus;
	}
}

void PresentationMap::prepare(MeshHandleAllocator& meshAllocator, MaterialHandleAllocator& materialAllocator,
	PresentationTextureCache& textures, Renderer& renderer, RenderScene& scene) {
	static constexpr std::size_t TilesPerFrame = 4;
	static constexpr std::size_t ObjectsPerFrame = 4;
	std::size_t prepared = 0;
	std::size_t objectBudget = ObjectsPerFrame;

	for (auto it = this->objectPending.begin(); objectBudget != 0 && it != this->objectPending.end();) {
		const auto tile = *it;

		if (this->objects.prepare(tile % TileGrid::Size, tile / TileGrid::Size, *this->tiles[tile], objectBudget,
				meshAllocator, materialAllocator, textures, renderer, scene, this->visibility)) {
			it = this->objectPending.erase(it);
		} else {
			++it;
		}
	}

	for (auto it = this->pending.begin(); prepared < TilesPerFrame && it != this->pending.end();) {
		const auto tile = *it;
		const TerrainMaterial& material = this->tiles[tile]->material();
		bool ready = true;

		for (std::size_t texture = 0; texture < material.texture_count(); ++texture) {
			if (!textures.ready(material.texture(texture))) {
				ready = false;
				break;
			}
		}

		if (!ready) {
			++it;
			continue;
		}

		const std::size_t x = tile % TileGrid::Size;
		const std::size_t y = tile / TileGrid::Size;
		this->terrain.load(x, y, *this->tiles[tile], *this->payloads[tile], meshAllocator, materialAllocator, textures,
			renderer, scene, this->visibility);
		this->payloads[tile].reset();
		++prepared;
		it = this->pending.erase(it);
	}

#ifdef NORTHREND_GPU_PROFILING
	this->objects.profile();
#endif
}

void PresentationMap::clear(MeshHandleAllocator& meshAllocator, MaterialHandleAllocator& materialAllocator,
	PresentationTextureCache& textures, Renderer& renderer, RenderScene& scene) {
	this->reset(0, meshAllocator, materialAllocator, textures, renderer, scene);
}

void PresentationMap::reset(const std::uint32_t generation, MeshHandleAllocator& meshAllocator,
	MaterialHandleAllocator& materialAllocator, PresentationTextureCache& textures, Renderer& renderer,
	RenderScene& scene) {
	this->terrain.clear(meshAllocator, materialAllocator, textures, renderer, scene, this->visibility);
	this->objects.clear(meshAllocator, materialAllocator, textures, renderer, scene, this->visibility);
	this->tiles.fill(nullptr);

	for (std::unique_ptr<TerrainPayload>& payload : this->payloads) {
		payload.reset();
	}

	this->pending.clear();
	this->objectPending.clear();
	this->tileFocus.reset();
	textures.clear(renderer);
	this->currentGeneration = generation;
}

void PresentationMap::update(const Camera& camera, const int width, const int height, Renderer& renderer,
	RenderScene& scene) {
	if (width <= 0 || height <= 0) {
		return;
	}

#ifdef NORTHREND_GPU_PROFILING
	static Timing cullingTiming;
	const auto start = std::chrono::steady_clock::now();
#endif
	scene.occlusion.validate(camera, width, height);
	this->visibility.update(camera, width, height);
	this->terrain.update(camera, width, height, renderer, scene, this->visibility);
	this->objects.update(camera, width, height, renderer, scene, this->visibility);
#ifdef NORTHREND_GPU_PROFILING
	const auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start);

	if (const auto summary = cullingTiming.record(elapsed.count())) {
		Timing::write("CPU map culling", *summary);
	}
#endif
}

void PresentationMap::retain_textures(const MapTile& tile, PresentationTextureCache& textures, Renderer& renderer) {
	const TerrainMaterial& material = tile.material();
	std::size_t retained = 0;

	try {
		for (; retained < material.texture_count(); ++retained) {
			textures.retain(material.texture(retained));
		}
	} catch (...) {
		while (retained != 0) {
			textures.release(material.texture(--retained), renderer);
		}

		throw;
	}
}

void PresentationMap::release_textures(const MapTile& tile, PresentationTextureCache& textures, Renderer& renderer) {
	const TerrainMaterial& material = tile.material();

	for (std::size_t texture = 0; texture < material.texture_count(); ++texture) {
		textures.release(material.texture(texture), renderer);
	}
}

}
