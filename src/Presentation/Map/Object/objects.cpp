#include "Presentation/Map/Object/objects.hpp"

#include "Presentation/Map/visibility.hpp"
#include "Presentation/Texture/cache.hpp"
#include "Render/camera.hpp"
#include "Render/frustum.hpp"
#include "Render/Material/allocator.hpp"
#include "Render/Mesh/allocator.hpp"
#include "Render/renderer.hpp"
#include "Render/scene.hpp"
#include "World/Map/Object/asset.hpp"
#include "World/Map/Object/placement.hpp"
#include "World/Map/Tile/tile.hpp"

#ifdef NORTHREND_GPU_PROFILING
#include "Debug/interval.hpp"
#include "Debug/log.hpp"
#include "Debug/timing.hpp"

#endif

#include <chrono>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace Northrend {

void PresentationMapObjects::load(const std::size_t x, const std::size_t y, const MapTile& tile) {
	if (x >= TileGrid::Size || y >= TileGrid::Size) {
		throw std::out_of_range("Presentation map object coordinate is outside the map");
	}

	PresentationMapObjectTile& destination = this->tiles[index(x, y)];
	destination.load(tile.objects(), this->residents);
	this->visibilityDirty = true;
}

void PresentationMapObjects::unload(const std::size_t x, const std::size_t y, MeshHandleAllocator& meshAllocator,
	MaterialHandleAllocator& materialAllocator, PresentationTextureCache& textures, Renderer& renderer,
	RenderScene& scene, MapVisibility& tiles) {
	if (x >= TileGrid::Size || y >= TileGrid::Size) {
		return;
	}

	PresentationMapObjectTile& tile = this->tiles[index(x, y)];

	for (auto* entry : tile.placements) {
		ResidentMapObject& resident = entry->second;

		if (--resident.references != 0) {
			continue;
		}

		if (resident.instance) {
			scene.invalidate_occlusion();
			resident.instance->remove(scene);
			tiles.remove(resident.slot.tile);
			auto* moved = this->worldInstances.back();
			moved->slot.index = resident.slot.index;
			this->worldInstances[resident.slot.index] = moved;
			this->worldInstances.pop_back();
		} else if (resident.prepared && resident.resource) {
			this->doodads.remove(*resident.resource, resident.slot, tiles, scene);
		}

		if (resident.resource) {
			this->release(resident.resource->model(), meshAllocator, materialAllocator, textures, renderer);
		}

		this->residents.erase(entry->first);
	}

	tile.placements.clear();
	tile.preparedCount = 0;
	this->visibilityDirty = true;
}

void PresentationMapObjects::clear(MeshHandleAllocator& meshAllocator, MaterialHandleAllocator& materialAllocator,
	PresentationTextureCache& textures, Renderer& renderer, RenderScene& scene, MapVisibility& tiles) {
	for (std::size_t tile = 0; tile < this->tiles.size(); ++tile) {
		const std::size_t x = tile % TileGrid::Size;
		const std::size_t y = tile / TileGrid::Size;
		this->unload(x, y, meshAllocator, materialAllocator, textures, renderer, scene, tiles);
	}

	auto& groups = scene.instance_groups();
	groups = {.transforms = {}, .opaque = {}, .blended = {}, .revision = groups.revision + 1};
	this->resources.clear();
	this->cameraRevision = 0;
	this->visibleInstances = 0;
	this->visibleSections = 0;
	this->viewportWidth = 0;
	this->viewportHeight = 0;
	this->visibilityDirty = true;
}

bool PresentationMapObjects::prepare(const std::size_t x, const std::size_t y, const MapTile& tile, std::size_t& budget,
	MeshHandleAllocator& meshAllocator, MaterialHandleAllocator& materialAllocator, PresentationTextureCache& textures,
	Renderer& renderer, RenderScene& scene, MapVisibility& tiles) {
	if (x >= TileGrid::Size || y >= TileGrid::Size) {
		return true;
	}

	auto& destination = this->tiles[index(x, y)];

	if (destination.placements.size() != tile.objects().size()) {
		this->unload(x, y, meshAllocator, materialAllocator, textures, renderer, scene, tiles);
		this->load(x, y, tile);
	}

	bool ready = true;

	for (std::size_t i = destination.preparedCount; i < destination.placements.size(); ++i) {
		auto* entry = destination.placements[i];
		auto& [placement, resident] = *entry;

		if (resident.prepared) {
			std::swap(destination.placements[destination.preparedCount++], destination.placements[i]);
			continue;
		}

		if (!resident.resource) {
			if (!placement.object.ready()) {
				ready = false;
				continue;
			}

			try {
				const auto model = placement.object.data();

				if (!model) {
					resident.prepared = true;
					continue;
				}

				if (budget == 0 && !this->resources.contains(model.get())) {
					ready = false;
					continue;
				}

				if (this->retain(model, textures, renderer)) {
					--budget;
				}

				resident.resource = this->resources.at(model.get()).get();
			} catch (...) {
				resident.instance.reset();
				resident.prepared = true;
				continue;
			}
		}

		auto& resource = *resident.resource;

		if (!resource.stored()) {
			if (budget == 0 || !resource.ready(textures)) {
				ready = false;
				continue;
			}

			resource.store(meshAllocator, materialAllocator, this->materials, textures, renderer);
			--budget;
		}

		if (placement.boundsFromModel) {
			this->doodads.add(resource, placement, index(x, y), resident.slot, tiles, scene);
		} else {
			auto instance = std::make_unique<PresentationMapObjectInstance>(resource.model(), placement);
			this->worldInstances.push_back(&resident);

			try {
				instance->publish(resource, scene);
			} catch (...) {
				this->worldInstances.pop_back();
				throw;
			}

			resident.slot = {index(x, y), this->worldInstances.size() - 1};
			tiles.add(resident.slot.tile, instance->minimum(), instance->maximum());
			resident.instance = std::move(instance);
		}

		std::swap(destination.placements[destination.preparedCount++], destination.placements[i]);
		resident.prepared = true;
		this->visibilityDirty = true;
	}

	return ready;
}

void PresentationMapObjects::update(const Camera& camera, const int width, const int height, Renderer& renderer,
	RenderScene& scene, const MapVisibility& tiles) {
	this->update_visibility(camera, width, height, scene, tiles);
	using namespace std::chrono;
	const auto time = static_cast<std::uint64_t>(
		duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());

	this->doodads.animate(time, renderer);
}

void PresentationMapObjects::update_visibility(const Camera& camera, int width, int height, RenderScene& scene,
	const MapVisibility& tiles) {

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
	const MapObjectLodView lodView {
		camera.position, camera.forward(), 0.5F * height / std::tan(camera.verticalFieldOfView * 0.5F)
	};
	std::size_t visibleInstances = 0;
	std::size_t visibleSections = 0;

	this->doodads.update(scene.instance_groups(), tiles, camera, width, height, scene.occlusion);

	for (const auto* object : this->worldInstances) {
		const auto& resident = *object;

		if (resident.instance && resident.instance->section_count() != 0) {
			const bool inView = frustum.intersects(resident.instance->minimum(), resident.instance->maximum(),
				tiles.planes(resident.slot.tile));
			visibleSections += resident.instance->update_visibility(frustum, inView, lodView, scene);
			visibleInstances += inView;
		}
	}

	this->occlusionVersion = scene.occlusion.version();
	this->cameraRevision = camera.revision;
	this->visibleInstances = visibleInstances;
	this->visibleSections = visibleSections;
	this->viewportWidth = width;
	this->viewportHeight = height;
	this->visibilityDirty = false;

#ifdef NORTHREND_GPU_PROFILING
	const auto cullingEnd = std::chrono::steady_clock::now();
	const double milliseconds = std::chrono::duration<double, std::milli>(cullingEnd - cullingStart).count();

	if (const auto summary = cullingTiming.record(milliseconds)) {
		Timing::write("CPU WMO culling", *summary);
	}
#endif
}

bool PresentationMapObjects::retain(const std::shared_ptr<const MapObjectAsset>& model,
	PresentationTextureCache& textures, Renderer& renderer) {
	const auto [position, inserted] = this->resources.try_emplace(model.get());

	if (!inserted) {
		position->second->add_reference();
		return false;
	}

	try {
		auto resource = std::make_unique<PresentationMapObjectResource>(model);
		resource->retain(textures, renderer);
		resource->add_reference();
		position->second = std::move(resource);
		return true;
	} catch (...) {
		this->resources.erase(position);
		throw;
	}
}

void PresentationMapObjects::release(const std::shared_ptr<const MapObjectAsset>& model,
	MeshHandleAllocator& meshAllocator, MaterialHandleAllocator& materialAllocator, PresentationTextureCache& textures,
	Renderer& renderer) {
	const auto position = this->resources.find(model.get());

	if (position == this->resources.end() || !position->second->remove_reference()) {
		return;
	}

	position->second->release(meshAllocator, materialAllocator, this->materials, textures, renderer);
	this->resources.erase(position);
}

#ifdef NORTHREND_GPU_PROFILING
void PresentationMapObjects::profile() const {
	static Interval interval;

	if (!interval.elapsed()) {
		return;
	}

	std::size_t instances = 0;
	std::size_t sections = 0;
	std::size_t pending = 0;
	std::size_t references = 0;

	for (const auto& [placement, resident] : this->residents) {
		references += resident.references;
		pending += !resident.prepared;

		if (resident.instance) {
			++instances;
			sections += resident.instance->section_count();
		}
	}

	Log::info("WMO: instances=", instances, " visible_instances=", this->visibleInstances, " sections=", sections,
		" visible_sections=", this->visibleSections, " resources=", this->resources.size(), " pending=", pending,
		" tile_references=", references, " shared_materials=", this->materials.size());
}
#endif

}
