#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <stdexcept>
#include <type_traits>

namespace Northrend {

template <class T>
[[nodiscard]] T read_little_endian(std::span<const std::byte> bytes, std::size_t offset, const char* error) {
	static_assert(std::is_same_v<T, std::uint16_t> || std::is_same_v<T, std::uint32_t>);

	if (offset > bytes.size() || bytes.size() - offset < sizeof(T)) {
		throw std::out_of_range(error);
	}

	std::array<std::byte, sizeof(T)> value;
	std::memcpy(value.data(), bytes.data() + offset, value.size());

	if constexpr (std::endian::native == std::endian::big) {
		std::reverse(value.begin(), value.end());
	}

	return std::bit_cast<T>(value);
}

}
