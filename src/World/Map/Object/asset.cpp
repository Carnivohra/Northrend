#include "World/Map/Object/asset.hpp"

#include "Asset/Format/M2/m2.hpp"
#include "Asset/Format/WMO/group.hpp"
#include "Asset/Format/WMO/wmo.hpp"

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

MapObjectAsset::MapObjectAsset(M2&& model) : modelGeometry(model) {
	this->modelMaterials.reserve(model.batches.size());
	for (const auto& batch : model.batches) {
		this->modelMaterials.push_back(MapObjectMaterial {
			.texture1 = texture(batch.texture),
			.texture2 = {},
			.flags = batch.flags,
			.blendMode = batch.blend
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
