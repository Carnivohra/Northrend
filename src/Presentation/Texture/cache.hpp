#pragma once

#include "Asset/id.hpp"
#include "Presentation/Texture/entry.hpp"
#include "Render/Texture/allocator.hpp"

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Northrend {

class AssetSystem;
class Renderer;
class TextureBlendData;
class TextureData;

class PresentationTextureCache final {
public:
	explicit PresentationTextureCache(AssetSystem& assets) noexcept;

	PresentationTextureCache(const PresentationTextureCache&) = delete;
	PresentationTextureCache& operator=(const PresentationTextureCache&) = delete;

	void retain(AssetId asset);
	void release(const AssetId& asset, Renderer& renderer);
	void tick(Renderer& renderer);
	void clear(Renderer& renderer);
	[[nodiscard]] TextureHandle store(const TextureData& data, Renderer& renderer);
	[[nodiscard]] TextureHandle store(const TextureBlendData& data, Renderer& renderer);
	void remove(TextureHandle texture, Renderer& renderer);
	[[nodiscard]] TextureHandle find(const AssetId& asset) const;
	[[nodiscard]] bool ready(const AssetId& asset) const;

private:
	struct PathHash {
		using is_transparent = void;

		std::size_t operator()(const std::string_view path) const noexcept {
			return std::hash<std::string_view> {}(path);
		}
	};

	using Entries = std::unordered_map<std::string, PresentationTextureEntry, PathHash, std::equal_to<>>;

	void remove_pending(const Entries::value_type& entry) noexcept;

	static constexpr std::size_t UploadsPerFrame = 4;

	AssetSystem& assets;
	TextureHandleAllocator handles;
	Entries entries;
	std::vector<Entries::value_type*> pending;
};

}
