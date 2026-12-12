#include "Presentation/Texture/cache.hpp"

#include "Asset/Format/BLP/blp.hpp"
#include "Asset/Stream/priority.hpp"
#include "Asset/system.hpp"
#include "Render/renderer.hpp"

#include <algorithm>
#include <exception>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace Northrend {

namespace {

TextureHandle store_texture(TextureHandleAllocator& handles, const auto& data, Renderer& renderer) {
	const TextureHandle texture = handles.allocate();

	try {
		renderer.store_texture(texture, data);
	} catch (...) {
		handles.release(texture);
		throw;
	}

	return texture;
}

}

PresentationTextureCache::PresentationTextureCache(AssetSystem& assets) noexcept : assets(assets) {}

void PresentationTextureCache::retain(AssetId asset) {
	const auto existing = this->entries.find(asset.path());

	if (existing != this->entries.end()) {
		++existing->second->references;
		return;
	}

	std::string key(asset.path());
	AssetRequest request = this->assets.request(std::move(asset), AssetPriority::background);
	const TextureHandle texture = this->handles.allocate();

	try {
		auto entry = std::make_unique<PresentationTextureEntry>(std::move(request), texture);
		const auto [stored, inserted] = this->entries.emplace(std::move(key), std::move(entry));

		if (!inserted) {
			throw std::runtime_error("Texture cache entry already exists");
		}

		try {
			this->pending.push_back(stored->second.get());
		} catch (...) {
			this->entries.erase(stored);
			throw;
		}
	} catch (...) {
		this->handles.release(texture);
		throw;
	}
}

void PresentationTextureCache::release(const AssetId& asset, Renderer& renderer) {
	const auto existing = this->entries.find(asset.path());

	if (existing == this->entries.end()) {
		return;
	}

	PresentationTextureEntry& entry = *existing->second;

	if (--entry.references != 0) {
		return;
	}

	if (entry.uploaded) {
		renderer.remove_texture(entry.texture);
	} else {
		this->remove_pending(entry);
	}

	this->handles.release(entry.texture);
	this->entries.erase(existing);
}

void PresentationTextureCache::tick(Renderer& renderer) {
	std::size_t uploaded = 0;
	std::size_t position = 0;

	while (position < this->pending.size() && uploaded < UploadsPerFrame) {
		PresentationTextureEntry& entry = *this->pending[position];

		if (!entry.request.ready()) {
			++position;
			continue;
		}

		const Blp blp = [&] {
			try {
				return Blp(entry.request.data());
			} catch (const std::exception& exception) {
				const auto stored = std::ranges::find_if(this->entries,
					[&entry](const auto& pair) { return pair.second.get() == &entry; });
				const std::string path = stored != this->entries.end() ? stored->first : "<unknown>";
				throw std::runtime_error("Failed to parse texture " + path + ": " + exception.what());
			}
		}();
		renderer.store_texture(entry.texture, blp.texture());
		entry.uploaded = true;
		entry.request = {};
		this->pending[position] = this->pending.back();
		this->pending.pop_back();
		++uploaded;
	}
}

void PresentationTextureCache::clear(Renderer& renderer) {
	std::vector<TextureHandle> uploaded;
	uploaded.reserve(this->entries.size());

	for (const auto& entryPair : this->entries) {
		if (entryPair.second->uploaded) {
			uploaded.push_back(entryPair.second->texture);
		}
	}

	renderer.remove_textures(uploaded);

	for (const auto& entryPair : this->entries) {
		this->handles.release(entryPair.second->texture);
	}

	this->pending.clear();
	this->entries.clear();
}

TextureHandle PresentationTextureCache::store(const TextureData& data, Renderer& renderer) {
	return store_texture(this->handles, data, renderer);
}

TextureHandle PresentationTextureCache::store(const TextureBlendData& data, Renderer& renderer) {
	return store_texture(this->handles, data, renderer);
}

void PresentationTextureCache::remove(const TextureHandle texture, Renderer& renderer) {
	renderer.remove_texture(texture);
	this->handles.release(texture);
}

TextureHandle PresentationTextureCache::find(const AssetId& asset) const {
	const auto existing = this->entries.find(asset.path());
	return existing != this->entries.end() ? existing->second->texture : TextureHandle {};
}

bool PresentationTextureCache::ready(const AssetId& asset) const {
	const auto existing = this->entries.find(asset.path());
	return existing != this->entries.end() && existing->second->uploaded;
}

void PresentationTextureCache::remove_pending(const PresentationTextureEntry& entry) noexcept {
	const auto existing = std::ranges::find(this->pending, &entry);

	if (existing == this->pending.end()) {
		return;
	}

	*existing = this->pending.back();
	this->pending.pop_back();
}

}
