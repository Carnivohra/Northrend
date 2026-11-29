#include "Presentation/Map/visibility.hpp"

#include "Render/camera.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace Northrend {

static_assert(TileGrid::TileCount <= std::numeric_limits<std::uint16_t>::max());

void MapVisibility::add(const std::size_t tile, const Vector3& minimum, const Vector3& maximum) noexcept {
	auto& entry = this->tiles[tile];
	auto& [low, high] = entry.bounds;
	if (entry.references++ == 0) {
		entry.position = static_cast<std::uint16_t>(this->activeCount);
		this->active[this->activeCount++] = static_cast<std::uint16_t>(tile);
		low = minimum;
		high = maximum;
	} else {
		if (minimum.x >= low.x && minimum.y >= low.y && minimum.z >= low.z && maximum.x <= high.x &&
			maximum.y <= high.y && maximum.z <= high.z) {
			return;
		}
		low = {std::min(low.x, minimum.x), std::min(low.y, minimum.y), std::min(low.z, minimum.z)};
		high = {std::max(high.x, maximum.x), std::max(high.y, maximum.y), std::max(high.z, maximum.z)};
	}
	this->dirty = true;
}

void MapVisibility::remove(const std::size_t tile) noexcept {
	auto& entry = this->tiles[tile];
	// Keep a conservative box until the final owner leaves, including owners from adjacent ADTs.
	if (--entry.references == 0) {
		const auto moved = this->active[--this->activeCount];
		this->active[entry.position] = moved;
		this->tiles[moved].position = entry.position;
		entry.planes = Frustum::Outside;
		this->dirty = true;
	}
}

float MapVisibility::camera_padding(const Vector3& minimum, const Vector3& maximum, const Vector3& eye) noexcept {
	const auto reach = [](float lo, float hi, float origin) {
		return std::max(std::abs(lo - origin), std::abs(hi - origin));
	};
	return CameraTravel +
		CameraAngle *
		(reach(minimum.x, maximum.x, eye.x) + reach(minimum.y, maximum.y, eye.y) + reach(minimum.z, maximum.z, eye.z));
}

void MapVisibility::update(const Camera& camera, const int width, const int height) {
	if (!this->view || this->cameraRevision != camera.revision || this->viewportWidth != width ||
		this->viewportHeight != height) {
		this->view.emplace(camera.projection(static_cast<float>(width) / height) * camera.view());
		this->cameraRevision = camera.revision;
		this->viewportWidth = width;
		this->viewportHeight = height;
	} else if (!this->dirty) {
		return;
	}

	this->visibleCount = 0;
	for (const auto tile : std::span(this->active).first(this->activeCount)) {
		auto& entry = this->tiles[tile];
		const auto& [lo, hi] = entry.bounds;
		// Expand the box, so an accepted plane is safe for exact terrain/WMO tests as well as cached M2 draws.
		const float pad = camera_padding(lo, hi, camera.position);
		entry.planes = this->view->intersecting_planes({lo.x - pad, lo.y - pad, lo.z - pad},
			{hi.x + pad, hi.y + pad, hi.z + pad});
		if (entry.planes != Frustum::Outside) {
			this->visible[this->visibleCount++] = tile;
		}
	}
	this->dirty = false;
}

}
