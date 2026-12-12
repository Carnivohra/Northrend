#pragma once

#include <cstddef>
#include <cstdint>

namespace Northrend {

enum class TextureFormat : std::uint8_t { bc1Srgb, bc2Srgb, bc3Srgb, r8Unorm, rgba8Unorm, bgra8Srgb };

[[nodiscard]] constexpr std::size_t texture_mip_size(TextureFormat format, std::uint32_t width,
	std::uint32_t height) noexcept {
	const auto pixels = static_cast<std::size_t>(width) * height;

	switch (format) {
	case TextureFormat::r8Unorm:
		return pixels;
	case TextureFormat::rgba8Unorm:
	case TextureFormat::bgra8Srgb:
		return pixels * 4;
	case TextureFormat::bc1Srgb:
	case TextureFormat::bc2Srgb:
	case TextureFormat::bc3Srgb: {
		const auto blocksX = (static_cast<std::size_t>(width) + 3) / 4;
		const auto blocksY = (static_cast<std::size_t>(height) + 3) / 4;
		return blocksX * blocksY * (format == TextureFormat::bc1Srgb ? 8 : 16);
	}
	}

	return 0;
}

}
