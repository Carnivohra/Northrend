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

Blp::Blp(std::shared_ptr<const AssetData> data) : data(std::move(data)) {
	if (!this->data || this->data->size() < sizeof(std::uint32_t)) {
		throw std::invalid_argument("BLP data is truncated");
	}

	const auto bytes = this->data->bytes();
	switch (read_uint32(bytes, 0)) {
	case 0x32504C42: // BLP2
		this->parse_version2(bytes);
		break;
	default:
		throw std::runtime_error("Unsupported BLP format");
	}
}

Blp::Format Blp::format() const noexcept {
	return this->pixelFormat;
}

std::uint32_t Blp::width() const noexcept {
	return this->imageWidth;
}

std::uint32_t Blp::height() const noexcept {
	return this->imageHeight;
}

std::size_t Blp::mip_count() const noexcept {
	return this->mipCount;
}

std::uint32_t Blp::mip_width(const std::size_t mip) const {
	if (mip >= this->mipCount) {
		throw std::out_of_range("BLP2 mip level is outside the texture");
	}

	return std::max(this->imageWidth >> mip, std::uint32_t {1});
}

std::uint32_t Blp::mip_height(const std::size_t mip) const {
	if (mip >= this->mipCount) {
		throw std::out_of_range("BLP2 mip level is outside the texture");
	}

	return std::max(this->imageHeight >> mip, std::uint32_t {1});
}

std::span<const std::byte> Blp::mip_data(const std::size_t mip) const {
	if (mip >= this->mipCount) {
		throw std::out_of_range("BLP2 mip level is outside the texture");
	}

	if (!this->decodedMips.empty()) {
		return this->decodedMips[mip];
	}

	return this->mipData[mip];
}

std::size_t Blp::mip_size(const std::uint32_t width, const std::uint32_t height) const noexcept {
	if (this->pixelFormat == Format::bgra8) {
		return static_cast<std::size_t>(width) * height * 4;
	}

	const std::size_t blocksX = (static_cast<std::size_t>(width) + 3) / 4;
	const std::size_t blocksY = (static_cast<std::size_t>(height) + 3) / 4;
	const std::size_t bytesPerBlock = this->pixelFormat == Format::bc1 ? 8 : 16;
	return blocksX * blocksY * bytesPerBlock;
}

std::uint32_t Blp::read_uint32(const std::span<const std::byte> bytes, const std::size_t offset) {
	return read_little_endian<std::uint32_t>(bytes, offset, "BLP2 value exceeds the available data");
}

}
