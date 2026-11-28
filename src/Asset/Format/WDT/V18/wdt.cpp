#include "Asset/Format/WDT/wdt.hpp"

#include "Asset/bytes.hpp"
#include "Asset/Chunk/id.hpp"
#include "Asset/Chunk/reader.hpp"

#include <optional>
#include <stdexcept>

namespace Northrend {

void Wdt::parse_version18(const std::span<const std::byte> bytes) {
	static constexpr ChunkId HeaderId {'D', 'H', 'P', 'M'};
	static constexpr ChunkId TilesId {'N', 'I', 'A', 'M'};
	static constexpr std::size_t HeaderSize = 32;
	static constexpr std::size_t TileSize = 8;
	static constexpr std::uint32_t ExistingTile = 0x1;

	ChunkReader reader(bytes);
	bool headerFound = false;
	bool tilesFound = false;

	while (const std::optional<Chunk> chunk = reader.next()) {
		if (chunk->id() == HeaderId) {
			if (headerFound || chunk->size() != HeaderSize) {
				throw std::runtime_error("WDT header chunk is invalid");
			}

			this->headerFlags = read_uint32(chunk->bytes(), 0);
			headerFound = true;
			continue;
		}

		if (chunk->id() == TilesId) {
			if (tilesFound || chunk->size() != Size * Size * TileSize) {
				throw std::runtime_error("WDT tile chunk is invalid");
			}

			for (std::size_t index = 0; index < this->tiles.size(); ++index) {
				this->tiles[index] = (read_uint32(chunk->bytes(), index * TileSize) & ExistingTile) != 0;
			}

			tilesFound = true;
		}
	}

	if (!headerFound || !tilesFound) {
		throw std::runtime_error("WDT is missing a required chunk");
	}
}

}
