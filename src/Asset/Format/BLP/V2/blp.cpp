#include "Asset/Format/BLP/blp.hpp"

#include "Asset/bytes.hpp"
#include "Asset/data.hpp"

#include <algorithm>
#include <bit>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace Northrend {

void Blp::parse_version2(const std::span<const std::byte> bytes) {
	static constexpr std::uint32_t Version = 1;
	static constexpr std::uint8_t Compressed = 2;
	static constexpr std::uint8_t Dxt1 = 0;
	static constexpr std::uint8_t Dxt3 = 1;
	static constexpr std::uint8_t Dxt5 = 7;
	static constexpr std::size_t HeaderSize = 148;
	static constexpr std::size_t MipOffsetsOffset = 20;
	static constexpr std::size_t MipSizesOffset = 84;

	if (bytes.size() < HeaderSize) {
		throw std::invalid_argument("BLP2 data is truncated");
	}

	if (read_uint32(bytes, 4) != Version) {
		throw std::runtime_error("Unsupported BLP format");
	}

	const auto encoding = std::to_integer<unsigned>(bytes[8]);
	const auto alphaBits = std::to_integer<unsigned>(bytes[9]);
	const bool indexed = encoding == 1;

	if (indexed || encoding == 3) {
		this->pixelFormat = Format::bgra8;
		if (indexed && alphaBits != 0 && alphaBits != 1 && alphaBits != 4 && alphaBits != 8) {
			throw std::runtime_error("Unsupported BLP2 palette alpha depth");
		}
	} else if (encoding == Compressed) {
		switch (std::to_integer<std::uint8_t>(bytes[10])) {
		case Dxt1:
			this->pixelFormat = Format::bc1;
			break;
		case Dxt3:
			this->pixelFormat = Format::bc2;
			break;
		case Dxt5:
			this->pixelFormat = Format::bc3;
			break;
		default:
			throw std::runtime_error("Unsupported BLP2 block compression format");
		}
	} else {
		throw std::runtime_error("Unsupported BLP2 color encoding");
	}

	this->imageWidth = read_uint32(bytes, 12);
	this->imageHeight = read_uint32(bytes, 16);

	if (this->imageWidth == 0 || this->imageHeight == 0) {
		throw std::runtime_error("BLP2 dimensions are invalid");
	}

	const bool hasMips = (std::to_integer<std::uint8_t>(bytes[11]) & 0x0FU) != 0;
	const std::size_t levels = hasMips ? std::bit_width(std::max(this->imageWidth, this->imageHeight)) :
										 std::size_t {1};

	if (levels > MaximumMipCount) {
		throw std::runtime_error("BLP2 contains too many mip levels");
	}

	std::size_t previousEnd = HeaderSize + (indexed ? 256 * 4 : 0);
	std::size_t validLevels = 0;

	for (std::size_t mip = 0; mip < levels; ++mip) {
		const std::size_t offset = read_uint32(bytes, MipOffsetsOffset + mip * sizeof(std::uint32_t));
		const std::size_t size = read_uint32(bytes, MipSizesOffset + mip * sizeof(std::uint32_t));

		if (mip != 0 && offset == 0 && size == 0) {
			break;
		}

		const std::uint32_t width = std::max(this->imageWidth >> mip, std::uint32_t {1});
		const std::uint32_t height = std::max(this->imageHeight >> mip, std::uint32_t {1});

		const std::uint64_t pixels = static_cast<std::uint64_t>(width) * height;
		if (this->pixelFormat == Format::bgra8 && pixels > std::numeric_limits<std::size_t>::max() / 4) {
			throw std::runtime_error("BLP2 mip dimensions are too large");
		}
		const std::size_t expectedSize = indexed ? pixels + (pixels * alphaBits + 7) / 8 :
												   this->mip_size(width, height);

		if (offset < previousEnd || offset > bytes.size() || size > bytes.size() - offset) {
			throw std::runtime_error("BLP2 mip " + std::to_string(mip) + " is invalid (offset " +
				std::to_string(offset) + ", size " + std::to_string(size) + ", expected " +
				std::to_string(expectedSize) + ", previous end " + std::to_string(previousEnd) + ')');
		}

		if (size != expectedSize) {
			if (mip == 0) {
				throw std::runtime_error("BLP2 base mip has an invalid size");
			}

			break;
		}

		this->mipData[mip] = bytes.subspan(offset, size);
		if (indexed) {
			const auto indices = this->mipData[mip].first(pixels);
			const auto alpha = this->mipData[mip].subspan(pixels);
			auto& output = this->decodedMips.emplace_back(pixels * 4);
			for (std::size_t i = 0; i < pixels; ++i) {
				const auto color = HeaderSize + 4 * std::to_integer<unsigned>(indices[i]);
				std::copy_n(bytes.data() + color, 3, output.data() + i * 4);
				unsigned opacity = 255;
				if (alphaBits != 0) {
					const unsigned mask = (1U << alphaBits) - 1;
					const auto packed = std::to_integer<unsigned>(alpha[i / (8 / alphaBits)]);
					opacity = ((packed >> ((i % (8 / alphaBits)) * alphaBits)) & mask) * 255 / mask;
				}
				output[i * 4 + 3] = static_cast<std::byte>(opacity);
			}
		}
		previousEnd = offset + size;
		++validLevels;
	}

	this->mipCount = static_cast<std::uint8_t>(validLevels);
}

}
