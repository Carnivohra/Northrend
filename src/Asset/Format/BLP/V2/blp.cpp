#include "Asset/Format/BLP/blp.hpp"

#include "Asset/bytes.hpp"
#include "Asset/data.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace Northrend {

namespace {

constexpr std::size_t HeaderSize = 148;
constexpr std::size_t PaletteSize = 256 * 4;
constexpr std::size_t MipOffsets = 20;
constexpr std::size_t MipSizes = 84;

TextureFormat pixel_format(unsigned encoding, unsigned compression) {
	switch (encoding) {
	case 1: // Indexed
	case 3: // BGRA
		return TextureFormat::bgra8Srgb;
	case 2: // Block compressed
		switch (compression) {
		case 0:
			return TextureFormat::bc1Srgb;
		case 1:
			return TextureFormat::bc2Srgb;
		case 7:
			return TextureFormat::bc3Srgb;
		default:
			throw std::runtime_error("Unsupported BLP2 block compression format");
		}
	default:
		throw std::runtime_error("Unsupported BLP2 color encoding");
	}
}

void decode_palette(std::span<const std::byte> palette, std::span<const std::byte> mip, unsigned alphaBits,
	std::span<std::byte> output) {
	const auto pixels = output.size() / 4;
	const auto alpha = mip.subspan(pixels);

	for (std::size_t i = 0; i < pixels; ++i) {
		const auto color = 4 * std::to_integer<unsigned>(mip[i]);
		std::copy_n(palette.data() + color, 3, output.data() + i * 4);
		unsigned opacity = 255;

		if (alphaBits != 0) {
			const auto mask = (1U << alphaBits) - 1;
			const auto packed = std::to_integer<unsigned>(alpha[i / (8 / alphaBits)]);
			opacity = ((packed >> ((i % (8 / alphaBits)) * alphaBits)) & mask) * 255 / mask;
		}

		output[i * 4 + 3] = static_cast<std::byte>(opacity);
	}
}

}

Blp::Image Blp::decode_version2(std::shared_ptr<const AssetData> data) {
	const auto bytes = data->bytes();

	if (bytes.size() < HeaderSize) {
		throw std::invalid_argument("BLP2 data is truncated");
	}

	const auto read = [bytes](std::size_t offset) {
		return read_little_endian<std::uint32_t>(bytes, offset, "BLP2 value exceeds the available data");
	};

	if (read(4) != 1) {
		throw std::runtime_error("Unsupported BLP format");
	}

	const auto encoding = std::to_integer<unsigned>(bytes[8]);
	const auto alphaBits = std::to_integer<unsigned>(bytes[9]);
	const auto format = pixel_format(encoding, std::to_integer<unsigned>(bytes[10]));
	const bool indexed = encoding == 1;

	if (indexed && alphaBits != 0 && alphaBits != 1 && alphaBits != 4 && alphaBits != 8) {
		throw std::runtime_error("Unsupported BLP2 palette alpha depth");
	}

	const auto width = read(12);
	const auto height = read(16);

	if (width == 0 || height == 0) {
		throw std::runtime_error("BLP2 dimensions are invalid");
	}

	const bool hasMips = (std::to_integer<unsigned>(bytes[11]) & 0x0F) != 0;
	const auto levels = hasMips ? std::bit_width(std::max(width, height)) : 1U;

	if (levels > MaximumMipCount) {
		throw std::runtime_error("BLP2 contains too many mip levels");
	}

	std::array<std::span<const std::byte>, MaximumMipCount> mips;
	std::array<std::size_t, MaximumMipCount> decodedSizes;
	std::size_t decodedSize = 0;
	std::size_t previousEnd = HeaderSize + (indexed ? PaletteSize : 0);
	std::size_t count = 0;
	const auto pixelsPerAlphaByte = indexed && alphaBits != 0 ? 8 / alphaBits : 0;

	for (; count < levels; ++count) {
		const std::size_t offset = read(MipOffsets + count * sizeof(std::uint32_t));
		const std::size_t size = read(MipSizes + count * sizeof(std::uint32_t));

		if (count != 0 && offset == 0 && size == 0) {
			break;
		}

		const auto mipWidth = std::max(width >> count, 1U);
		const auto mipHeight = std::max(height >> count, 1U);
		const auto pixels = static_cast<std::uint64_t>(mipWidth) * mipHeight;

		if (format == TextureFormat::bgra8Srgb && pixels > std::numeric_limits<std::size_t>::max() / 4) {
			throw std::runtime_error("BLP2 mip dimensions are too large");
		}

		const auto mipSize = texture_mip_size(format, mipWidth, mipHeight);
		const auto alphaSize = pixelsPerAlphaByte ? (pixels + pixelsPerAlphaByte - 1) / pixelsPerAlphaByte : 0;
		const auto expectedSize = indexed ? pixels + alphaSize : mipSize;

		if (offset < previousEnd || offset > bytes.size() || size > bytes.size() - offset) {
			throw std::runtime_error("BLP2 mip " + std::to_string(count) + " is invalid (offset " +
				std::to_string(offset) + ", size " + std::to_string(size) + ", expected " +
				std::to_string(expectedSize) + ", previous end " + std::to_string(previousEnd) + ')');
		}

		if (size == 0 || size != expectedSize) {
			if (count == 0) {
				throw std::runtime_error("BLP2 base mip has an invalid size");
			}

			break;
		}

		mips[count] = bytes.subspan(offset, size);
		previousEnd = offset + size;

		if (indexed) {
			if (mipSize > std::numeric_limits<std::size_t>::max() - decodedSize) {
				throw std::runtime_error("BLP2 palette data is too large");
			}

			decodedSizes[count] = mipSize;
			decodedSize += mipSize;
		}
	}

	if (indexed) {
		const auto palette = bytes.subspan(HeaderSize, PaletteSize);
		std::vector<std::byte> decoded(decodedSize);
		auto remaining = std::span(decoded);

		for (std::size_t level = 0; level < count; ++level) {
			const auto output = remaining.first(decodedSizes[level]);
			decode_palette(palette, mips[level], alphaBits, output);
			mips[level] = output;
			remaining = remaining.subspan(output.size());
		}

		data = std::make_shared<AssetData>(std::move(decoded));
	}

	return {TextureData(format, width, height, std::span(mips).first(count)), std::move(data)};
}

}
