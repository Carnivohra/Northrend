#include "Asset/Format/M2/m2.hpp"

#include "Asset/bytes.hpp"

namespace Northrend {
M2::M2(const std::span<const std::byte> model, const std::span<const std::byte> skin) {
	if (read_little_endian<std::uint32_t>(model, 0, "Truncated M2 header") != 0x3032444D) {
		throw std::runtime_error("Expected MD20 model");
	}

	switch (read_little_endian<std::uint32_t>(model, 4, "Truncated M2 version")) {
	case 264:
		parse_version264(model, skin);
		break;
	default:
		throw std::runtime_error("Unsupported M2 version");
	}
}

}
