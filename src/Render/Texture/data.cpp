#include "Render/Texture/data.hpp"

#include <algorithm>
#include <bit>
#include <stdexcept>

namespace Northrend {

TextureData::TextureData(const TextureFormat format, const std::uint32_t width, const std::uint32_t height,
	const std::span<const std::span<const std::byte>> mips) : TextureData(format, width, height, 1, mips, false) {}

TextureData::TextureData(const TextureFormat format, const std::uint32_t width, const std::uint32_t height,
	const std::uint32_t layers, const std::span<const std::span<const std::byte>> mips) :
	TextureData(format, width, height, layers, mips, true) {}

TextureData::TextureData(const TextureFormat format, const std::uint32_t width, const std::uint32_t height,
	const std::uint32_t layers, const std::span<const std::span<const std::byte>> mips, const bool array) :
	mipData(mips.begin(), mips.end()), pixelFormat(format), imageWidth(width), imageHeight(height), imageLayers(layers),
	imageArray(array) {
	if (this->imageWidth == 0 || this->imageHeight == 0 || this->imageLayers == 0 || this->mipData.empty()) {
		throw std::invalid_argument("Texture data is incomplete");
	}

	const std::size_t maximumMipCount = std::bit_width(std::max(this->imageWidth, this->imageHeight));

	if (this->mipData.size() > maximumMipCount) {
		throw std::invalid_argument("Texture contains too many mip levels");
	}

	for (std::size_t mip = 0; mip < this->mipData.size(); ++mip) {
		const auto layerSize = texture_mip_size(format, this->mip_width(mip), this->mip_height(mip));

		if (this->mipData[mip].size_bytes() != layerSize * layers) {
			throw std::invalid_argument("Texture mip level has an invalid size");
		}
	}
}

TextureFormat TextureData::format() const noexcept {
	return this->pixelFormat;
}

std::uint32_t TextureData::width() const noexcept {
	return this->imageWidth;
}

std::uint32_t TextureData::height() const noexcept {
	return this->imageHeight;
}

std::uint32_t TextureData::layers() const noexcept {
	return this->imageLayers;
}

bool TextureData::array() const noexcept {
	return this->imageArray;
}

std::size_t TextureData::mip_count() const noexcept {
	return this->mipData.size();
}

namespace {

unsigned texel_alpha(TextureFormat format, std::span<const std::byte> bytes, std::uint32_t width, std::uint32_t x,
	std::uint32_t y) {
	const auto data = reinterpret_cast<const unsigned char*>(bytes.data());

	if (format == TextureFormat::bgra8Srgb || format == TextureFormat::rgba8Unorm) {
		return data[(static_cast<std::size_t>(y) * width + x) * 4 + 3];
	}

	const unsigned pixel = (y % 4) * 4 + x % 4;
	const std::size_t block = static_cast<std::size_t>(y / 4) * ((width + 3ULL) / 4) + x / 4;

	if (format == TextureFormat::bc1Srgb) {
		const auto* b = data + block * 8;
		const unsigned a = b[0] + 256U * b[1], c = b[2] + 256U * b[3];
		return a <= c && ((b[4 + pixel / 4] >> ((pixel % 4) * 2)) & 3) == 3 ? 0 : 255;
	}

	const auto* b = data + block * 16;

	if (format == TextureFormat::bc2Srgb) {
		return ((b[pixel / 2] >> ((pixel % 2) * 4)) & 15) * 17;
	}

	const unsigned bit = 3 * pixel;
	const unsigned pair = b[2 + bit / 8] | (unsigned(b[3 + bit / 8]) << 8);
	const unsigned code = (pair >> (bit % 8)) & 7;

	if (code < 2) {
		return b[code];
	}

	if (b[0] > b[1]) {
		return ((8 - code) * b[0] + (code - 1) * b[1]) / 7;
	}

	if (code < 6) {
		return ((6 - code) * b[0] + (code - 1) * b[1]) / 5;
	}

	return code == 6 ? 0 : 255;
}

// Estimate the area surviving a linearly filtered alpha test. Small mips are
// measured exhaustively and large levels use a bounded, stratified sample.
float cutout_coverage(const TextureData& data, std::size_t level) {
	const auto width = data.mip_width(level), height = data.mip_height(level);
	const auto nx = std::min(width, 32U), ny = std::min(height, 32U);
	const auto bytes = data.mip(level);
	unsigned covered = 0;

	for (unsigned j = 0; j < ny; ++j) {
		for (unsigned i = 0; i < nx; ++i) {
			const auto x = static_cast<unsigned>((i + ((j * 17 + i * 7) % 31 + 0.5) / 31) * width / nx);
			const auto y = static_cast<unsigned>((j + ((i * 13 + j * 5) % 31 + 0.5) / 31) * height / ny);
			const auto nextX = x + 1 == width ? 0 : x + 1, nextY = y + 1 == height ? 0 : y + 1;
			const auto a = texel_alpha(data.format(), bytes, width, x, y);
			const auto b = texel_alpha(data.format(), bytes, width, nextX, y);
			const auto c = texel_alpha(data.format(), bytes, width, x, nextY);
			const auto d = texel_alpha(data.format(), bytes, width, nextX, nextY);

			for (unsigned u : {1U, 3U}) {
				const unsigned top = a * (4 - u) + b * u, bottom = c * (4 - u) + d * u;
				covered += 3 * top + bottom >= 8 * 255;
				covered += top + 3 * bottom >= 8 * 255;
			}
		}
	}

	return static_cast<float>(covered) / static_cast<float>(4 * nx * ny);
}

}

TextureData::Pixel TextureData::texel(std::size_t level, std::uint32_t x, std::uint32_t y) const {
	const auto width = mip_width(level);

	if (array() || x >= width || y >= mip_height(level)) {
		throw std::out_of_range("Texel is outside the 2D texture");
	}

	const auto bytes = mip(level);
	const auto* data = reinterpret_cast<const std::uint8_t*>(bytes.data());
	const auto at = static_cast<std::size_t>(y) * width + x;

	if (format() == TextureFormat::r8Unorm) {
		return {data[at], 0, 0, 255};
	}

	if (format() == TextureFormat::rgba8Unorm || format() == TextureFormat::bgra8Srgb) {
		const auto* p = data + at * 4;
		return format() == TextureFormat::bgra8Srgb ? Pixel {p[2], p[1], p[0], p[3]} : Pixel {p[0], p[1], p[2], p[3]};
	}

	const bool bc1 = format() == TextureFormat::bc1Srgb;
	const auto* b = data + ((y / 4) * ((width + 3ULL) / 4) + x / 4) * (bc1 ? 8 : 16);
	const auto* rgb = b + (bc1 ? 0 : 8);
	const unsigned c0 = rgb[0] + rgb[1] * 256, c1 = rgb[2] + rgb[3] * 256;
	const unsigned code = (rgb[4 + y % 4] >> (2 * (x % 4))) & 3;
	const auto expand = [](unsigned c) -> Pixel {
		const unsigned r = c >> 11, g = (c >> 5) & 63, b = c & 31;
		return {
			std::uint8_t((r << 3) | (r >> 2)), std::uint8_t((g << 2) | (g >> 4)), std::uint8_t((b << 3) | (b >> 2)), 255
		};
	};
	const auto a = expand(c0), c = expand(c1);
	Pixel out = code == 0 ? a : c;

	if (code >= 2) {
		for (int k = 0; k < 3; ++k) {
			out[k] = bc1 && c0 <= c1 ? (code == 2 ? (a[k] + c[k]) / 2 : 0) :
									   ((4 - code) * a[k] + (code - 1) * c[k]) / 3;
		}
	}

	out[3] = static_cast<std::uint8_t>(texel_alpha(format(), bytes, width, x, y));
	return out;
}

std::size_t TextureData::cutout_mip_count() const {
	if (this->array() || this->mip_count() == 1 || this->format() == TextureFormat::r8Unorm) {
		return this->mip_count();
	}

	const float reference = cutout_coverage(*this, 0);

	if (reference == 0.0F) {
		return this->mip_count();
	}

	for (std::size_t level = 1; level < this->mip_count(); ++level) {
		if (cutout_coverage(*this, level) < reference * 0.75F) {
			return level;
		}
	}

	return this->mip_count();
}

std::uint32_t TextureData::mip_width(const std::size_t mip) const {
	if (mip >= this->mipData.size()) {
		throw std::out_of_range("Texture mip level is outside the texture");
	}

	return std::max(this->imageWidth >> mip, std::uint32_t {1});
}

std::uint32_t TextureData::mip_height(const std::size_t mip) const {
	if (mip >= this->mipData.size()) {
		throw std::out_of_range("Texture mip level is outside the texture");
	}

	return std::max(this->imageHeight >> mip, std::uint32_t {1});
}

std::span<const std::byte> TextureData::mip(const std::size_t mip) const {
	return this->mipData.at(mip);
}

}
