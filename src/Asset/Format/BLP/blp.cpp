#include "Asset/Format/BLP/blp.hpp"

#include "Asset/bytes.hpp"
#include "Asset/data.hpp"

#include <stdexcept>
#include <utility>

namespace Northrend {

Blp::Blp(std::shared_ptr<const AssetData> data) : image(decode(std::move(data))) {}

const TextureData& Blp::texture() const& noexcept {
	return this->image.texture;
}

Blp::Image Blp::decode(std::shared_ptr<const AssetData> data) {
	if (!data || data->size() < sizeof(std::uint32_t)) {
		throw std::invalid_argument("BLP data is truncated");
	}

	switch (read_little_endian<std::uint32_t>(data->bytes(), 0, "BLP data is truncated")) {
	case 0x32504C42: // BLP2
		return decode_version2(std::move(data));
	default:
		throw std::runtime_error("Unsupported BLP format");
	}
}

}
