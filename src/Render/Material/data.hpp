#pragma once

#include "Render/Texture/texture.hpp"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <span>

namespace Northrend {

struct MaterialProperties final {
	static constexpr std::uint32_t Impostor = 0x10000U;
	std::uint32_t shader = 0;
	std::uint32_t blendMode = 0;
	std::uint32_t flags = 0;
	std::uint32_t textureCount = 0;
	std::uint32_t indexedTextures = 0;
	auto operator<=>(const MaterialProperties&) const = default;
};

class MaterialData final {
public:
	static constexpr std::size_t MaximumTextures = 64;
	MaterialData(std::span<const TextureHandle> textures, TextureHandle alpha, TextureHandle blended,
		MaterialProperties properties = {}) noexcept;

	[[nodiscard]] std::span<const TextureHandle> textures() const noexcept;
	[[nodiscard]] TextureHandle alpha() const noexcept;
	[[nodiscard]] TextureHandle blended() const noexcept;
	[[nodiscard]] MaterialProperties properties() const noexcept;

private:
	std::span<const TextureHandle> materialTextures;
	TextureHandle alphaTexture;
	TextureHandle blendedTexture;
	MaterialProperties materialProperties;
};

}
