#pragma once

#include "Render/Material/data.hpp"
#include "Render/Material/material.hpp"

#include <cstddef>
#include <map>
#include <optional>
#include <vector>

namespace Northrend {

class MaterialHandleAllocator;
class Renderer;

class PresentationMaterialCache final {
public:
	PresentationMaterialCache() = default;
	PresentationMaterialCache(const PresentationMaterialCache&) = delete;
	PresentationMaterialCache& operator=(const PresentationMaterialCache&) = delete;

	[[nodiscard]] MaterialHandle retain(const MaterialData& data, MaterialHandleAllocator& allocator,
		Renderer& renderer);
	void release(MaterialHandle handle, MaterialHandleAllocator& allocator, Renderer& renderer);
	[[nodiscard]] std::size_t size() const noexcept;

private:
	struct Key final {
		std::vector<TextureHandle> textures;
		TextureHandle alpha;
		TextureHandle blended;
		MaterialProperties properties;
		MeshHandle effects;
		auto operator<=>(const Key&) const = default;
	};

	struct Entry final {
		MaterialHandle handle;
		std::size_t references = 0;
	};

	using Entries = std::map<Key, Entry>;
	Entries entries;
	std::vector<std::optional<Entries::iterator>> byHandle;
};

}
