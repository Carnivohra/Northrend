#include "Asset/Format/ADT/adt.hpp"

#include "Asset/bytes.hpp"
#include "Asset/Chunk/id.hpp"
#include "Asset/Chunk/reader.hpp"

#include <algorithm>
#include <bit>
#include <bitset>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace Northrend {

Adt::Adt(std::shared_ptr<const AssetData> data) : data(std::move(data)) {
	if (this->data == nullptr || this->data->empty()) {
		throw std::invalid_argument("ADT data is empty");
	}

	const std::span<const std::byte> bytes = this->data->bytes();
	this->fileVersion = chunk_version(bytes, "ADT");

	switch (this->fileVersion) {
	case 18:
		this->parse_version18(bytes);
		break;
	default:
		throw std::runtime_error("Unsupported ADT version: " + std::to_string(this->fileVersion));
	}
}

std::uint32_t Adt::version() const noexcept {
	return this->fileVersion;
}

float Adt::position_x(const std::size_t x, const std::size_t y) const {
	return this->positionsX[index(x, y)];
}

float Adt::position_y(const std::size_t x, const std::size_t y) const {
	return this->positionsY[index(x, y)];
}

float Adt::base_height(const std::size_t x, const std::size_t y) const {
	return this->baseHeights[index(x, y)];
}

float Adt::height_offset(const std::size_t x, const std::size_t y, const std::size_t vertex) const {
	if (vertex >= HeightsPerChunk) {
		throw std::out_of_range("ADT height vertex is outside the terrain chunk");
	}

	return read_float(this->heightData[index(x, y)], vertex * sizeof(float));
}

float Adt::height(const std::size_t x, const std::size_t y, const std::size_t vertex) const {
	return this->base_height(x, y) + this->height_offset(x, y, vertex);
}

std::array<std::int8_t, 3> Adt::normal(const std::size_t x, const std::size_t y, const std::size_t vertex) const {
	if (vertex >= HeightsPerChunk) {
		throw std::out_of_range("ADT normal vertex is outside the terrain chunk");
	}

	const std::span<const std::byte> normals = this->normalData[index(x, y)];
	const std::size_t offset = vertex * 3;
	return {
		std::bit_cast<std::int8_t>(std::to_integer<std::uint8_t>(normals[offset])),
		std::bit_cast<std::int8_t>(std::to_integer<std::uint8_t>(normals[offset + 1])),
		std::bit_cast<std::int8_t>(std::to_integer<std::uint8_t>(normals[offset + 2]))
	};
}

std::uint32_t Adt::holes(const std::size_t x, const std::size_t y) const {
	return this->holeMasks[index(x, y)];
}

std::size_t Adt::texture_count() const noexcept {
	return this->textureNames.size();
}

std::string_view Adt::texture_name(const std::size_t texture) const {
	return this->textureNames.at(texture);
}

std::size_t Adt::layer_count(const std::size_t x, const std::size_t y) const {
	return this->layerCounts[index(x, y)];
}

std::uint32_t Adt::layer_texture(const std::size_t x, const std::size_t y, const std::size_t layer) const {
	return read_uint32(this->layerData[index(x, y)], this->layer_offset(x, y, layer));
}

std::uint32_t Adt::layer_flags(const std::size_t x, const std::size_t y, const std::size_t layer) const {
	return read_uint32(this->layerData[index(x, y)], this->layer_offset(x, y, layer) + 4);
}

std::uint32_t Adt::layer_effect(const std::size_t x, const std::size_t y, const std::size_t layer) const {
	return read_uint32(this->layerData[index(x, y)], this->layer_offset(x, y, layer) + 12);
}

std::span<const std::byte> Adt::alpha_data(const std::size_t x, const std::size_t y, const std::size_t layer) const {
	const std::size_t cell = index(x, y);
	const std::size_t entry = this->layer_offset(x, y, layer);
	const std::uint32_t flags = read_uint32(this->layerData[cell], entry + 4);

	if ((flags & LayerHasAlpha) == 0) {
		return {};
	}

	const std::size_t begin = read_uint32(this->layerData[cell], entry + 8);
	std::size_t end = this->alphaData[cell].size();

	for (std::size_t candidate = 0; candidate < this->layerCounts[cell]; ++candidate) {
		const std::size_t candidateEntry = candidate * LayerSize;
		const std::uint32_t candidateFlags = read_uint32(this->layerData[cell], candidateEntry + 4);

		if ((candidateFlags & LayerHasAlpha) == 0) {
			continue;
		}

		const std::size_t candidateOffset = read_uint32(this->layerData[cell], candidateEntry + 8);

		if (candidateOffset > begin && candidateOffset < end) {
			end = candidateOffset;
		}
	}

	return this->alphaData[cell].subspan(begin, end - begin);
}

std::span<const Adt::M2Placement> Adt::m2_placements() const noexcept {
	return this->m2Placements;
}

std::span<const Adt::WmoPlacement> Adt::wmo_placements() const noexcept {
	return this->wmoPlacements;
}

void Adt::decode_alpha(const std::size_t x, const std::size_t y, const std::size_t layer, const bool highResolution,
	const std::span<std::uint8_t, AlphaTexels> output) const {
	const std::size_t cell = index(x, y);
	const std::uint32_t flags = this->layer_flags(x, y, layer);
	const std::span<const std::byte> input = this->alpha_data(x, y, layer);

	if (input.empty()) {
		throw std::invalid_argument("ADT texture layer has no alpha map");
	}

	if ((flags & LayerAlphaCompressed) != 0) {
		decode_alpha_rle(input, output);
	} else if (highResolution) {
		if (input.size() < AlphaTexels) {
			throw std::runtime_error("ADT 8-bit alpha map is truncated");
		}

		for (std::size_t texel = 0; texel < AlphaTexels; ++texel) {
			output[texel] = std::to_integer<std::uint8_t>(input[texel]);
		}
	} else {
		decode_alpha_packed(input, output);
	}

	if ((this->terrainFlags[cell] & DoNotFixAlpha) == 0) {
		correct_alpha_edges(output);
	}
}

void Adt::decode_alpha_rle(const std::span<const std::byte> input, const std::span<std::uint8_t, AlphaTexels> output) {
	std::size_t source = 0;
	std::size_t destination = 0;

	while (destination < output.size()) {
		if (source >= input.size()) {
			throw std::runtime_error("ADT compressed alpha map is truncated");
		}

		const std::uint8_t header = std::to_integer<std::uint8_t>(input[source++]);
		const std::size_t count = header & 0x7FU;

		if (count == 0 || count > output.size() - destination) {
			throw std::runtime_error("ADT compressed alpha map contains an invalid run");
		}

		if ((header & 0x80U) != 0) {
			if (source >= input.size()) {
				throw std::runtime_error("ADT compressed alpha map run is truncated");
			}

			const std::uint8_t value = std::to_integer<std::uint8_t>(input[source++]);
			std::fill_n(output.begin() + static_cast<std::ptrdiff_t>(destination), count, value);
		} else {
			if (count > input.size() - source) {
				throw std::runtime_error("ADT compressed alpha map literals are truncated");
			}

			for (std::size_t value = 0; value < count; ++value) {
				output[destination + value] = std::to_integer<std::uint8_t>(input[source + value]);
			}

			source += count;
		}

		destination += count;
	}
}

void Adt::decode_alpha_packed(const std::span<const std::byte> input,
	const std::span<std::uint8_t, AlphaTexels> output) {
	static constexpr std::size_t PackedSize = AlphaTexels / 2;

	if (input.size() < PackedSize) {
		throw std::runtime_error("ADT 4-bit alpha map is truncated");
	}

	for (std::size_t texel = 0; texel < AlphaTexels; ++texel) {
		const std::uint8_t packed = std::to_integer<std::uint8_t>(input[texel / 2]);
		const std::uint8_t value = texel % 2 == 0 ? packed & 0x0FU : packed >> 4U;
		output[texel] = static_cast<std::uint8_t>(value * 17U);
	}
}

void Adt::correct_alpha_edges(const std::span<std::uint8_t, AlphaTexels> alpha) noexcept {
	for (std::size_t row = 0; row < AlphaSize - 1; ++row) {
		const std::size_t rowOffset = row * AlphaSize;
		alpha[rowOffset + AlphaSize - 1] = alpha[rowOffset + AlphaSize - 2];
	}

	const std::size_t sourceRow = (AlphaSize - 2) * AlphaSize;
	const std::size_t destinationRow = (AlphaSize - 1) * AlphaSize;
	std::copy_n(alpha.begin() + static_cast<std::ptrdiff_t>(sourceRow), AlphaSize,
		alpha.begin() + static_cast<std::ptrdiff_t>(destinationRow));
}

std::size_t Adt::index(const std::size_t x, const std::size_t y) {
	if (x >= Size || y >= Size) {
		throw std::out_of_range("ADT terrain coordinate is outside the tile");
	}

	return y * Size + x;
}

std::size_t Adt::layer_offset(const std::size_t x, const std::size_t y, const std::size_t layer) const {
	const std::size_t cell = index(x, y);

	if (layer >= this->layerCounts[cell]) {
		throw std::out_of_range("ADT texture layer is outside the terrain chunk");
	}

	return layer * LayerSize;
}

std::string_view Adt::read_name(const std::span<const std::byte> names, const std::span<const std::byte> offsets,
	const std::size_t index) {
	if (offsets.size() % sizeof(std::uint32_t) != 0 || index >= offsets.size() / sizeof(std::uint32_t)) {
		throw std::out_of_range("ADT map object name index exceeds the offset table");
	}

	const std::size_t begin = read_uint32(offsets, index * sizeof(std::uint32_t));

	if (begin >= names.size()) {
		throw std::runtime_error("ADT map object name offset exceeds the name block");
	}

	std::size_t end = begin;

	while (end < names.size() && names[end] != std::byte {0}) {
		++end;
	}

	if (end == names.size()) {
		throw std::runtime_error("ADT map object name is not terminated");
	}

	if (end == begin) {
		throw std::runtime_error("ADT contains an empty map object name");
	}

	return {reinterpret_cast<const char*>(names.data() + begin), end - begin};
}

std::uint16_t Adt::read_uint16(const std::span<const std::byte> bytes, const std::size_t offset) {
	return read_little_endian<std::uint16_t>(bytes, offset, "ADT value exceeds the available data");
}

std::uint32_t Adt::read_uint32(const std::span<const std::byte> bytes, const std::size_t offset) {
	return read_little_endian<std::uint32_t>(bytes, offset, "ADT value exceeds the available data");
}

float Adt::read_float(const std::span<const std::byte> bytes, const std::size_t offset) {
	return std::bit_cast<float>(read_uint32(bytes, offset));
}

}
