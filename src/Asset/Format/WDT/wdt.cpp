#include "Asset/Format/WDT/wdt.hpp"

#include "Asset/bytes.hpp"
#include "Asset/Chunk/id.hpp"
#include "Asset/Chunk/reader.hpp"

#include <optional>
#include <stdexcept>
#include <string>

namespace Northrend {

Wdt::Wdt(const std::span<const std::byte> bytes) {
	this->fileVersion = chunk_version(bytes, "WDT");

	switch (this->fileVersion) {
	case 18:
		this->parse_version18(bytes);
		break;
	default:
		throw std::runtime_error("Unsupported WDT version: " + std::to_string(this->fileVersion));
	}
}

std::uint32_t Wdt::version() const noexcept {
	return this->fileVersion;
}

std::uint32_t Wdt::flags() const noexcept {
	return this->headerFlags;
}

bool Wdt::has_tile(const std::size_t x, const std::size_t y) const noexcept {
	return x < Size && y < Size && this->tiles[y * Size + x];
}

std::size_t Wdt::tile_count() const noexcept {
	return this->tiles.count();
}

std::uint32_t Wdt::read_uint32(const std::span<const std::byte> bytes, const std::size_t offset) {
	return read_little_endian<std::uint32_t>(bytes, offset, "WDT value exceeds the available data");
}

}
