#include "World/Map/Tile/tile.hpp"

#include "World/Map/Object/loader.hpp"

#include <unordered_map>

namespace Northrend {

MapTile::MapTile(const Adt& adt, const TerrainPayload& payload, MapObjectLoader& objects, const AssetPriority priority,
	const std::uint32_t generation) : terrainGeometry(adt, payload), terrainMaterial(adt) {
	this->mapObjects.reserve(adt.wmo_placements().size() + adt.m2_placements().size());
	std::unordered_map<std::string_view, MapObjectHandle> models;

	for (const auto& placement : adt.m2_placements()) {
		auto [model, inserted] = models.try_emplace(placement.asset);

		if (inserted) {
			model->second = objects.reference(placement.asset, priority, generation);
		}

		this->mapObjects.push_back(MapObjectPlacement {
			.object = model->second,
			.position = placement.position,
			.rotation = placement.rotation,
			.minimum = {},
			.maximum = {},
			.id = placement.id,
			.flags = placement.flags,
			.doodadSet = 0,
			.nameSet = 0,
			.scale = placement.scale / 1024.0F,
			.boundsFromModel = true
		});
	}

	for (const Adt::WmoPlacement& placement : adt.wmo_placements()) {
		this->mapObjects.push_back(MapObjectPlacement {
			.object = objects.reference(placement.asset, priority, generation),
			.position = placement.position,
			.rotation = placement.rotation,
			.minimum = placement.minimum,
			.maximum = placement.maximum,
			.id = placement.id,
			.flags = placement.flags,
			.doodadSet = placement.doodadSet,
			.nameSet = placement.nameSet,
			.scale = placement.scale
		});
	}
}

const TerrainGeometry& MapTile::terrain() const noexcept {
	return this->terrainGeometry;
}

const TerrainMaterial& MapTile::material() const noexcept {
	return this->terrainMaterial;
}

std::span<const MapObjectPlacement> MapTile::objects() const noexcept {
	return this->mapObjects;
}

}
