#pragma once

#include "World/Map/Object/geometry.hpp"
#include "World/Map/Object/material.hpp"
#include "World/Map/Object/impostor.hpp"

#include "Asset/Format/M2/animation.hpp"

#include <optional>
#include <span>
#include <stop_token>
#include <string_view>
#include <vector>

namespace Northrend {

class MapObjectAsset final {
public:
	explicit MapObjectAsset(M2&& model, bool simplify = true, bool preserveBranches = false);
	MapObjectAsset(const Wmo& root, std::span<const WmoGroup> groups, std::stop_token stopToken = {});

	M2Animation animation;
	std::optional<ObjectImpostor> impostor;
	[[nodiscard]] const MapObjectGeometry& geometry() const noexcept;
	[[nodiscard]] std::span<const MapObjectMaterial> materials() const noexcept;

private:
	[[nodiscard]] static std::optional<AssetId> texture(std::string_view path);

	MapObjectGeometry modelGeometry;
	std::vector<MapObjectMaterial> modelMaterials;
};

}
