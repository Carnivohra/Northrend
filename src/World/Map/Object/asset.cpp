#include "World/Map/Object/asset.hpp"

#include "Asset/Format/M2/m2.hpp"
#include "Asset/Format/WMO/group.hpp"
#include "Asset/Format/WMO/wmo.hpp"

#include "Render/Material/data.hpp"

#include <algorithm>
#include <array>
#include <optional>

namespace Northrend {

std::optional<AssetId> MapObjectAsset::texture(const std::string_view path) {
	return path.empty() ? std::nullopt : std::optional<AssetId>(std::in_place, path);
}

MapObjectAsset::MapObjectAsset(const Wmo& root, const std::span<const WmoGroup> groups,
	const std::stop_token stopToken) : modelGeometry(root, groups, stopToken) {
	this->modelMaterials.reserve(root.header().materialCount);

	for (std::size_t index = 0; index < root.header().materialCount; ++index) {
		const Wmo::Material& material = root.material(index);
		this->modelMaterials.push_back(MapObjectMaterial {
			.texture1 = texture(material.texture1),
			.texture2 = texture(material.texture2),
			.flags = material.flags,
			.shader = material.shader,
			.blendMode = material.blendMode
		});
	}
}

MapObjectAsset::MapObjectAsset(M2&& model, bool simplify, bool preserveBranches) :
	modelGeometry(model, simplify, preserveBranches) {
	animation = std::move(model.animation);
	constexpr std::array<std::uint32_t, 7> blendModes {0, 1, 2, 10, 3, 4, 5};
	this->modelMaterials.reserve(model.batches.size());

	for (const auto& batch : model.batches) {
		auto blend = batch.blend < blendModes.size() ? blendModes[batch.blend] : batch.blend;

		if (batch.layer && blend < 2) {
			const auto& layer = animation.layers[batch.layer - 1];
			const auto fades = [](const M2Animation::Track& track) {
				return std::ranges::any_of(track.values, [](const auto& value) { return value[0] < 1.0F; });
			};
			if ((layer.color != M2Animation::None && fades(animation.colors[layer.color].alpha)) ||
				(layer.weight != M2Animation::None && fades(animation.weights[layer.weight]))) {
				blend = 2;
			}
		}

		this->modelMaterials.push_back(MapObjectMaterial {
			.texture1 = texture(batch.texture),
			.texture2 = texture(batch.texture2),
			.flags = batch.flags,
			.shader = MaterialProperties::M2 | batch.shader | (std::uint32_t(batch.blend) << 10),
			.blendMode = blend,
			.layer = batch.layer,
			.wrap = batch.wrap
		});
	}
}

const MapObjectGeometry& MapObjectAsset::geometry() const noexcept {
	return this->modelGeometry;
}

std::span<const MapObjectMaterial> MapObjectAsset::materials() const noexcept {
	return this->modelMaterials;
}

}
