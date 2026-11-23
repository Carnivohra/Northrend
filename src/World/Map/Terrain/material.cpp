#include "World/Map/Terrain/material.hpp"

#include <stdexcept>

namespace Northrend {

TerrainMaterial::TerrainMaterial(const Adt& adt) {
	this->textures.reserve(adt.texture_count());

	for (std::size_t texture = 0; texture < adt.texture_count(); ++texture) {
		this->textures.emplace_back(adt.texture_name(texture));
	}

	for (std::size_t y = 0; y < Adt::Size; ++y) {
		for (std::size_t x = 0; x < Adt::Size; ++x) {
			this->layerCounts[index(x, y)] = static_cast<std::uint8_t>(adt.layer_count(x, y));
		}
	}
}

std::size_t TerrainMaterial::texture_count() const noexcept {
	return this->textures.size();
}

const AssetId& TerrainMaterial::texture(const std::size_t texture) const {
	return this->textures.at(texture);
}

std::size_t TerrainMaterial::layer_count(const std::size_t x, const std::size_t y) const {
	return this->layerCounts.at(index(x, y));
}

std::size_t TerrainMaterial::index(const std::size_t x, const std::size_t y) {
	if (x >= Adt::Size || y >= Adt::Size) {
		throw std::out_of_range("Terrain material coordinate is outside the tile");
	}

	return y * Adt::Size + x;
}

}
