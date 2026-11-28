#pragma once

#include "Asset/Format/ADT/adt.hpp"
#include "Asset/id.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace Northrend {

class TerrainMaterial final {
public:
	explicit TerrainMaterial(const Adt& adt);

	[[nodiscard]] std::size_t texture_count() const noexcept;
	[[nodiscard]] const AssetId& texture(std::size_t texture) const;
	[[nodiscard]] std::size_t layer_count(std::size_t x, std::size_t y) const;

private:
	[[nodiscard]] static std::size_t index(std::size_t x, std::size_t y);

	std::vector<AssetId> textures;
	std::array<std::uint8_t, Adt::ChunkCount> layerCounts {};
};

}
