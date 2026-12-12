#include "Asset/Chunk/reader.hpp"

#include "Asset/bytes.hpp"

#include <cstdint>
#include <stdexcept>
#include <string>

namespace Northrend {

std::uint32_t chunk_version(const std::span<const std::byte> bytes, const std::string_view format) {
	static constexpr ChunkId VersionId {'R', 'E', 'V', 'M'};
	ChunkReader reader(bytes);
	std::optional<std::uint32_t> version;

	while (const auto chunk = reader.next()) {
		if (chunk->id() == VersionId) {
			if (version || chunk->size() != sizeof(std::uint32_t)) {
				throw std::runtime_error(std::string(format) + " version chunk is invalid");
			}

			version = read_little_endian<std::uint32_t>(chunk->bytes(), 0, "Invalid MVER chunk");
		}
	}

	if (!version) {
		throw std::runtime_error(std::string(format) + " is missing its format version");
	}

	return *version;
}

ChunkReader::ChunkReader(std::span<const std::byte> bytes) noexcept : data(bytes) {}

std::optional<Chunk> ChunkReader::next() {
	constexpr std::size_t headerSize = 8;

	if (this->empty()) {
		return std::nullopt;
	}

	const std::size_t remaining = this->data.size() - this->offset;

	if (remaining < headerSize) {
		throw std::runtime_error("Truncated chunk header at offset " + std::to_string(this->offset));
	}

	const std::byte* header = this->data.data() + this->offset;
	const ChunkId identifier = ChunkId::from_bytes(header);
	const std::uint32_t size = std::to_integer<std::uint32_t>(header[4]) |
		std::to_integer<std::uint32_t>(header[5]) << 8U | std::to_integer<std::uint32_t>(header[6]) << 16U |
		std::to_integer<std::uint32_t>(header[7]) << 24U;

	if (size > remaining - headerSize) {
		throw std::runtime_error("Chunk payload exceeds the asset at offset " + std::to_string(this->offset));
	}

	const std::size_t payloadOffset = this->offset + headerSize;
	const std::span<const std::byte> payload = this->data.subspan(payloadOffset, size);
	this->offset = payloadOffset + size;

	return Chunk(identifier, payload);
}

bool ChunkReader::empty() const noexcept {
	return this->offset == this->data.size();
}

std::size_t ChunkReader::position() const noexcept {
	return this->offset;
}

}
