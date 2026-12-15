#include "Presentation/Material/cache.hpp"

#include "Render/Material/allocator.hpp"
#include "Render/renderer.hpp"

#include <stdexcept>

namespace Northrend {

MaterialHandle PresentationMaterialCache::retain(const MaterialData& data, MaterialHandleAllocator& allocator,
	Renderer& renderer) {
	auto [it, inserted] = this->entries.try_emplace(Key {
		.textures = {data.textures().begin(), data.textures().end()},
		.alpha = data.alpha(),
		.blended = data.blended(),
		.properties = data.properties(),
		.effects = data.effects()
	});
	Entry& entry = it->second;

	if (inserted) {
		try {
			entry.handle = allocator.allocate();

			if (entry.handle.id() > this->byHandle.max_size()) {
				throw std::overflow_error("Material handle exceeds the presentation cache capacity");
			}

			const auto size = static_cast<std::size_t>(entry.handle.id());

			if (this->byHandle.size() < size) {
				this->byHandle.resize(size);
			}

			renderer.store_material(entry.handle, data);
			this->byHandle[size - 1] = it;
		} catch (...) {
			if (entry.handle) {
				allocator.release(entry.handle);
			}

			this->entries.erase(it);
			throw;
		}
	}

	++entry.references;
	return entry.handle;
}

void PresentationMaterialCache::release(const MaterialHandle handle, MaterialHandleAllocator& allocator,
	Renderer& renderer) {
	if (!handle || handle.id() > this->byHandle.size()) {
		return;
	}

	auto& slot = this->byHandle[static_cast<std::size_t>(handle.id() - 1)];

	if (!slot) {
		return;
	}

	auto it = *slot;

	if (it->second.references > 1) {
		--it->second.references;
		return;
	}

	renderer.remove_material(handle);
	allocator.release(handle);
	slot.reset();
	this->entries.erase(it);
}

std::size_t PresentationMaterialCache::size() const noexcept {
	return this->entries.size();
}

}
