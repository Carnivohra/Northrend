#include "Presentation/Map/Object/objects.hpp"

#include "Presentation/Map/Object/model.hpp"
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

#include <chrono>
#endif

#include <algorithm>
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
	RenderScene& scene) {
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
			resident.instance->remove(scene);
			this->release(resident.instance->model(), meshAllocator, materialAllocator, textures, renderer);
		}
		this->residents.erase(entry->first);
	}

	tile.placements.clear();
	this->visibilityDirty = true;
	this->collect();
}

void PresentationMapObjects::clear(MeshHandleAllocator& meshAllocator, MaterialHandleAllocator& materialAllocator,
	PresentationTextureCache& textures, Renderer& renderer, RenderScene& scene) {
	for (std::size_t tile = 0; tile < this->tiles.size(); ++tile) {
		const std::size_t x = tile % TileGrid::Size;
		const std::size_t y = tile / TileGrid::Size;
		this->unload(x, y, meshAllocator, materialAllocator, textures, renderer, scene);
	}

	this->resources.clear();
	this->models.clear();
	this->cameraRevision = 0;
	this->visibleInstances = 0;
	this->visibleSections = 0;
	this->viewportWidth = 0;
	this->viewportHeight = 0;
	this->visibilityDirty = true;
}

bool PresentationMapObjects::prepare(const std::size_t x, const std::size_t y, const MapTile& tile, std::size_t& budget,
	MeshHandleAllocator& meshAllocator, MaterialHandleAllocator& materialAllocator, PresentationTextureCache& textures,
	Renderer& renderer, RenderScene& scene) {
	if (x >= TileGrid::Size || y >= TileGrid::Size) {
		return true;
	}

	auto& destination = this->tiles[index(x, y)];

	if (destination.placements.size() != tile.objects().size()) {
		this->unload(x, y, meshAllocator, materialAllocator, textures, renderer, scene);
		this->load(x, y, tile);
	}

	bool ready = true;

	for (auto* entry : destination.placements) {
		auto& [placement, resident] = *entry;

		if (resident.prepared) {
			continue;
		}

		if (!resident.instance) {
			if (!placement.object.ready()) {
				ready = false;
				continue;
			}

			try {
				const auto object = placement.object.data();

				if (!object) {
					resident.prepared = true;
					continue;
				}

				const auto model = this->model(object, budget);

				if (!model) {
					ready = false;
					continue;
				}

				resident.instance.emplace(model, placement);
				this->retain(model, textures, renderer);
			} catch (...) {
				resident.instance.reset();
				resident.prepared = true;
				continue;
			}
		}

		auto& resource = *this->resources.at(resident.instance->model().get());

		if (!resource.stored()) {
			if (budget == 0 || !resource.ready(textures)) {
				ready = false;
				continue;
			}

			resource.store(meshAllocator, materialAllocator, this->materials, textures, renderer);
			--budget;
		}

		resident.instance->publish(resource, scene);
		resident.prepared = true;
		this->visibilityDirty = true;
	}

	return ready;
}

void PresentationMapObjects::update(const Camera& camera, const int width, const int height, RenderScene& scene) {
	if (width <= 0 || height <= 0 ||
		(!this->visibilityDirty && camera.revision == this->cameraRevision && width == this->viewportWidth &&
			height == this->viewportHeight)) {
		return;
	}

#ifdef NORTHREND_GPU_PROFILING
	static Timing cullingTiming;
	const auto cullingStart = std::chrono::steady_clock::now();
#endif

	const float aspectRatio = static_cast<float>(width) / static_cast<float>(height);
	const Frustum frustum(camera.projection(aspectRatio) * camera.view());
	std::size_t visibleInstances = 0;
	std::size_t visibleSections = 0;

	for (auto& [placement, resident] : this->residents) {
		if (resident.instance && resident.instance->section_count() != 0) {
			const bool inView = frustum.intersects(resident.instance->minimum(), resident.instance->maximum());
			visibleSections += resident.instance->update_visibility(frustum, inView, scene);
			visibleInstances += inView;
		}
	}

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

std::shared_ptr<const PresentationMapObjectModel>
PresentationMapObjects::model(const std::shared_ptr<const MapObjectAsset>& object, std::size_t& budget) {
	const auto position = this->models.find(object.get());

	if (position != this->models.end()) {
		if (std::shared_ptr<const PresentationMapObjectModel> existing = position->second.lock()) {
			return existing;
		}

		this->models.erase(position);
	}

	if (budget == 0) {
		return nullptr;
	}

	auto result = std::make_shared<PresentationMapObjectModel>(*object);
	this->models.emplace(object.get(), result);
	--budget;
	return result;
}

void PresentationMapObjects::retain(const std::shared_ptr<const PresentationMapObjectModel>& model,
	PresentationTextureCache& textures, Renderer& renderer) {
	const auto [position, inserted] = this->resources.try_emplace(model.get());

	if (!inserted) {
		position->second->add_reference();
		return;
	}

	try {
		auto resource = std::make_unique<PresentationMapObjectResource>(model);
		resource->retain(textures, renderer);
		resource->add_reference();
		position->second = std::move(resource);
	} catch (...) {
		this->resources.erase(position);
		throw;
	}
}

void PresentationMapObjects::release(const std::shared_ptr<const PresentationMapObjectModel>& model,
	MeshHandleAllocator& meshAllocator, MaterialHandleAllocator& materialAllocator, PresentationTextureCache& textures,
	Renderer& renderer) {
	const auto position = this->resources.find(model.get());

	if (position == this->resources.end() || !position->second->remove_reference()) {
		return;
	}

	position->second->release(meshAllocator, materialAllocator, this->materials, textures, renderer);
	this->resources.erase(position);
}

void PresentationMapObjects::collect() noexcept {
	for (auto position = this->models.begin(); position != this->models.end();) {
		if (position->second.expired()) {
			position = this->models.erase(position);
			continue;
		}

		++position;
	}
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
