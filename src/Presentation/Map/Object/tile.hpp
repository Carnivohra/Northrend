#pragma once

#include "Presentation/Map/Object/instance.hpp"
#include "Presentation/Map/Object/doodads.hpp"
#include "World/Map/Object/placement.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace Northrend {

struct ResidentMapObject final {
	std::size_t references = 0;
	std::unique_ptr<PresentationMapObjectInstance> instance;
	PresentationMapObjectResource* resource = nullptr;
	DoodadSlot slot {};
	bool prepared = false;
};

struct PlacementHash final {
	std::size_t operator()(const MapObjectPlacement& placement) const noexcept {
		return placement.id;
	}
};

struct SamePlacement final {
	bool operator()(const MapObjectPlacement& a, const MapObjectPlacement& b) const noexcept;
};

using ResidentMapObjects = std::unordered_map<MapObjectPlacement, ResidentMapObject, PlacementHash, SamePlacement>;

class PresentationMapObjectTile final {
public:
	std::size_t preparedCount = 0;
	void load(std::span<const MapObjectPlacement> placements, ResidentMapObjects& residents);
	// unordered_map nodes stay at the same address across rehashes.
	std::vector<ResidentMapObjects::value_type*> placements;
};

}
