#include "Presentation/Map/Object/tile.hpp"

#include "World/Map/Object/placement.hpp"

#include <stdexcept>

namespace Northrend {

bool SamePlacement::operator()(const MapObjectPlacement& a, const MapObjectPlacement& b) const noexcept {
	return a.id == b.id && a.position == b.position && a.rotation == b.rotation && a.scale == b.scale &&
		a.flags == b.flags && a.doodadSet == b.doodadSet && a.nameSet == b.nameSet && a.minimum == b.minimum &&
		a.maximum == b.maximum && a.object.asset() == b.object.asset();
}

void PresentationMapObjectTile::load(const std::span<const MapObjectPlacement> placements,
	ResidentMapObjects& residents) {
	if (!this->placements.empty()) {
		throw std::logic_error("A loaded WMO tile must be released before replacement");
	}

	this->placements.reserve(placements.size());

	try {
		for (const MapObjectPlacement& placement : placements) {
			auto entry = residents.try_emplace(placement).first;
			++entry->second.references;
			this->placements.push_back(&*entry);
		}
	} catch (...) {
		for (auto* entry : this->placements) {
			if (--entry->second.references == 0) {
				residents.erase(entry->first);
			}
		}

		this->placements.clear();
		throw;
	}
}

}
