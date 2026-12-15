#pragma once

#include "Render/Texture/texture.hpp"
#include "Render/Mesh/mesh.hpp"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <span>

namespace Northrend {

struct MaterialProperties final {
	static constexpr std::uint32_t Impostor = 0x10000U;
	static constexpr std::uint32_t M2 = 0x20000U;
	std::uint32_t shader = 0;
	std::uint32_t blendMode = 0;
	std::uint32_t flags = 0;
	std::uint32_t textureCount = 0;
	std::uint32_t indexedTextures = 0;
	std::uint32_t layer = 0, skin = 0, wrap = 15;
	[[nodiscard]] bool uses_effects() const noexcept {
		return (shader & M2) && (skin || layer || (shader & 31U) > 1 || (textureCount > 1 && !indexedTextures));
	}

	auto operator<=>(const MaterialProperties&) const = default;
};

class MaterialData final {
public:
	static constexpr std::size_t MaximumTextures = 64;
	MaterialData(std::span<const TextureHandle> textures, TextureHandle alpha, TextureHandle blended,
		MaterialProperties properties = {}, MeshHandle effects = {}) noexcept;

	[[nodiscard]] std::span<const TextureHandle> textures() const noexcept;
	[[nodiscard]] TextureHandle alpha() const noexcept;
	[[nodiscard]] TextureHandle blended() const noexcept;
	[[nodiscard]] MaterialProperties properties() const noexcept;

	[[nodiscard]] MeshHandle effects() const noexcept {
		return effectMesh;
	}

private:
	MeshHandle effectMesh;
	std::span<const TextureHandle> materialTextures;
	TextureHandle alphaTexture;
	TextureHandle blendedTexture;
	MaterialProperties materialProperties;
};

}
