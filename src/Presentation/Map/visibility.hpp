#pragma once

#include "Render/Cluster/bounds.hpp"
#include "Render/frustum.hpp"
#include "World/Map/Tile/grid.hpp"

#include <array>
#include <optional>
#include <span>

namespace Northrend {

struct Camera;

class MapVisibility final {
public:
	void add(std::size_t tile, const Vector3& minimum, const Vector3& maximum) noexcept;
	void remove(std::size_t tile) noexcept;
	void update(const Camera& camera, int width, int height);

	[[nodiscard]] const Frustum& frustum() const noexcept {
		return *this->view;
	}

	[[nodiscard]] Frustum::PlaneMask planes(std::size_t tile) const noexcept {
		return this->tiles[tile].planes;
	}

	[[nodiscard]] std::span<const std::uint16_t> visible_tiles() const noexcept {
		return std::span(this->visible).first(this->visibleCount);
	}

	// Doodad draws can be reused while the camera stays within this translation and rotation.
	static constexpr float CameraTravel = 12.0F;
	static constexpr float CameraAngle = 0.006F;
	[[nodiscard]] static float camera_padding(const Vector3& minimum, const Vector3& maximum,
		const Vector3& eye) noexcept;

private:
	struct Tile {
		RenderClusterBounds bounds;
		std::size_t references = 0;
		std::uint16_t position = 0;
		Frustum::PlaneMask planes = Frustum::Outside;
	};

	std::array<Tile, TileGrid::TileCount> tiles {};
	std::array<std::uint16_t, TileGrid::TileCount> active {}, visible {};
	std::size_t activeCount = 0, visibleCount = 0;
	std::optional<Frustum> view;
	std::uint64_t cameraRevision = 0;
	int viewportWidth = 0, viewportHeight = 0;
	bool dirty = true;
};

}
