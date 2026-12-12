#pragma once

#include "Math/vector.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stop_token>
#include <vector>

namespace Northrend {
class AssetRequest;
class MapObjectAsset;

// Orthographic views of a static model, used only while its entire bounding sphere
// projects to a few pixels. Color, normal and front-surface depth come from the skin.
struct ObjectImpostor final {
	static constexpr unsigned Tile = 16, Yaw = 12, Pitch = 7;
	static constexpr unsigned Width = Tile * Yaw, Height = Tile * Pitch;
	using Pixel = std::array<std::uint8_t, 4>;
	std::vector<Pixel> color, surface;
	Vector3 center;
	float radius = 0.0F;

	static bool eligible(const MapObjectAsset& asset);
	ObjectImpostor(const MapObjectAsset& asset, std::span<const AssetRequest> textures, std::stop_token stop);
};
}
