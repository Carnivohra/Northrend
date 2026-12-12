#pragma once

#include "Asset/Format/ADT/adt.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace Northrend {

class TerrainPayload final {
public:
	struct AlphaRegion {
		std::uint8_t layer = 0;
		std::uint8_t channel = 0;
	};

	static constexpr std::size_t MaximumMipCount = 7;

	TerrainPayload(const Adt& adt, bool highResolutionAlpha);

	[[nodiscard]] AlphaRegion alpha_region(std::size_t x, std::size_t y) const;
	[[nodiscard]] std::size_t alpha_layer_count() const noexcept;
	[[nodiscard]] std::size_t alpha_mip_count() const noexcept;
	[[nodiscard]] std::span<const std::byte> alpha_mip(std::size_t level) const;

	[[nodiscard]] bool weighted_alpha() const noexcept {
		return weightedAlpha;
	}

private:
	std::array<AlphaRegion, Adt::ChunkCount> regions {};
	std::uint16_t layerCount = 0;
	bool weightedAlpha;
	std::array<std::size_t, MaximumMipCount> alphaMipOffsets {};
	std::array<std::size_t, MaximumMipCount> alphaMipSizes {};
	std::vector<std::byte> alphaMaps;
	std::uint8_t alphaMipCount = 0;
};

}
