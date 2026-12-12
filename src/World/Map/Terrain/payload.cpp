#include "World/Map/Terrain/payload.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace Northrend {

TerrainPayload::TerrainPayload(const Adt& adt, const bool highResolutionAlpha) : weightedAlpha(highResolutionAlpha) {
	// Pack up to four masks in one RGBA slice. A chunk's weights remain adjacent,
	// so both the native terrain shader and the preblend pass still use one filtered fetch.
	std::array<unsigned, Adt::ChunkCount> used {};

	for (unsigned masks = Adt::MaximumLayers - 1; masks != 0; --masks) {
		for (std::size_t chunk = 0; chunk < Adt::ChunkCount; ++chunk) {
			if (adt.layer_count(chunk % Adt::Size, chunk / Adt::Size) != masks + 1) {
				continue;
			}

			std::size_t slice = 0;

			while (used[slice] + masks > 4) {
				++slice;
			}

			regions[chunk] = {static_cast<std::uint8_t>(slice), static_cast<std::uint8_t>(used[slice])};
			used[slice] += masks;
			layerCount = std::max(layerCount, static_cast<std::uint16_t>(slice + 1));
		}
	}

	layerCount = std::max(layerCount, std::uint16_t {1});
	static constexpr std::size_t Channels = 4;
	static constexpr std::size_t LayerBytes = Adt::AlphaTexels * Channels;
	std::array<std::uint8_t, Adt::AlphaTexels> decoded;
	constexpr std::size_t MipChainTexels = (4 * Adt::AlphaTexels - 1) / 3;
	this->alphaMaps.reserve(this->layerCount * Channels * MipChainTexels);
	this->alphaMaps.resize(this->layerCount * LayerBytes);

	for (std::size_t y = 0; y < Adt::Size; ++y) {
		for (std::size_t x = 0; x < Adt::Size; ++x) {
			const std::size_t layerCount = adt.layer_count(x, y);

			if (layerCount <= 1) {
				continue;
			}

			const std::size_t cell = y * Adt::Size + x;
			const auto region = regions[cell];
			const std::size_t offset = region.layer * LayerBytes + region.channel;

			for (std::size_t layer = 1; layer < layerCount; ++layer) {
				adt.decode_alpha(x, y, layer, highResolutionAlpha, decoded);

				for (std::size_t texel = 0; texel < decoded.size(); ++texel) {
					this->alphaMaps[offset + texel * Channels + layer - 1] = std::byte {decoded[texel]};
				}
			}
		}
	}

	this->alphaMipOffsets[0] = 0;
	this->alphaMipSizes[0] = this->alphaMaps.size();
	this->alphaMipCount = 1;
	std::size_t sourceSize = Adt::AlphaSize;

	while (sourceSize > 1) {
		const std::size_t destinationSize = sourceSize / 2;
		const std::size_t sourceOffset = this->alphaMipOffsets[this->alphaMipCount - 1];
		const std::size_t destinationOffset = this->alphaMaps.size();
		const std::size_t destinationBytes = static_cast<std::size_t>(this->layerCount) * destinationSize *
			destinationSize * Channels;
		this->alphaMaps.resize(destinationOffset + destinationBytes);

		for (std::size_t layer = 0; layer < this->layerCount; ++layer) {
			const std::size_t sourceLayer = sourceOffset + layer * sourceSize * sourceSize * Channels;
			const std::size_t destinationLayer = destinationOffset +
				layer * destinationSize * destinationSize * Channels;

			for (std::size_t y = 0; y < destinationSize; ++y) {
				for (std::size_t x = 0; x < destinationSize; ++x) {
					for (std::size_t channel = 0; channel < Channels; ++channel) {
						std::uint32_t value = 0;

						for (std::size_t offsetY = 0; offsetY < 2; ++offsetY) {
							for (std::size_t offsetX = 0; offsetX < 2; ++offsetX) {
								const std::size_t source = sourceLayer +
									((y * 2 + offsetY) * sourceSize + x * 2 + offsetX) * Channels + channel;
								value += std::to_integer<std::uint8_t>(this->alphaMaps[source]);
							}
						}

						const std::size_t destination = destinationLayer + (y * destinationSize + x) * Channels +
							channel;
						this->alphaMaps[destination] = static_cast<std::byte>((value + 2) / 4);
					}
				}
			}
		}

		this->alphaMipOffsets[this->alphaMipCount] = destinationOffset;
		this->alphaMipSizes[this->alphaMipCount] = destinationBytes;
		++this->alphaMipCount;
		sourceSize = destinationSize;
	}
}

TerrainPayload::AlphaRegion TerrainPayload::alpha_region(const std::size_t x, const std::size_t y) const {
	if (x >= Adt::Size || y >= Adt::Size) {
		throw std::out_of_range("Terrain payload coordinate is outside the tile");
	}

	return this->regions[y * Adt::Size + x];
}

std::size_t TerrainPayload::alpha_layer_count() const noexcept {
	return this->layerCount;
}

std::size_t TerrainPayload::alpha_mip_count() const noexcept {
	return this->alphaMipCount;
}

std::span<const std::byte> TerrainPayload::alpha_mip(const std::size_t level) const {
	if (level >= this->alphaMipCount) {
		throw std::out_of_range("Terrain alpha mip level is outside the payload");
	}

	return std::span<const std::byte>(this->alphaMaps)
		.subspan(this->alphaMipOffsets[level], this->alphaMipSizes[level]);
}

}
