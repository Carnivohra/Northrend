#include "Presentation/Map/Object/resource.hpp"

#include "Presentation/Material/cache.hpp"
#include "World/Map/Object/geometry.hpp"
#include "World/Map/Object/material.hpp"
#include "World/Map/Object/asset.hpp"
#include "Presentation/Texture/cache.hpp"
#include "Render/Material/allocator.hpp"
#include "Render/Material/data.hpp"
#include "Render/Mesh/allocator.hpp"
#include "Render/Mesh/data.hpp"
#include "Render/renderer.hpp"

#include <array>
#include <span>
#include <utility>

namespace Northrend {

PresentationMapObjectResource::PresentationMapObjectResource(std::shared_ptr<const MapObjectAsset> model) noexcept :
	objectModel(std::move(model)) {}

void PresentationMapObjectResource::retain(PresentationTextureCache& textures, Renderer& renderer) {
	if (this->texturesRetained) {
		return;
	}

	std::size_t textureCount = 0;

	for (const MapObjectMaterial& material : this->objectModel->materials()) {
		textureCount += static_cast<std::size_t>(material.texture1.has_value());
		textureCount += static_cast<std::size_t>(material.texture2.has_value());
	}

	this->retainedTextures.reserve(textureCount);

	try {
		for (const MapObjectMaterial& material : this->objectModel->materials()) {
			if (material.texture1) {
				textures.retain(*material.texture1);
				this->retainedTextures.push_back(&*material.texture1);
			}

			if (material.texture2) {
				textures.retain(*material.texture2);
				this->retainedTextures.push_back(&*material.texture2);
			}
		}
	} catch (...) {
		for (const AssetId* texture : this->retainedTextures) {
			textures.release(*texture, renderer);
		}

		this->retainedTextures.clear();
		throw;
	}

	this->texturesRetained = true;
}

void PresentationMapObjectResource::release(MeshHandleAllocator& meshAllocator,
	MaterialHandleAllocator& materialAllocator, PresentationMaterialCache& sharedMaterials,
	PresentationTextureCache& textures, Renderer& renderer) {
	if (this->objectMesh) {
		renderer.remove_mesh(this->objectMesh);
		meshAllocator.release(this->objectMesh);
		this->objectMesh = {};
	}

	for (const MaterialHandle material : this->objectMaterials) {
		if (material) {
			sharedMaterials.release(material, materialAllocator, renderer);
		}
	}

	this->objectMaterials.clear();

	for (const AssetId* texture : this->retainedTextures) {
		textures.release(*texture, renderer);
	}

	this->retainedTextures.clear();
	this->texturesRetained = false;
	this->uploadComplete = false;
}

bool PresentationMapObjectResource::ready(const PresentationTextureCache& textures) const {
	for (const AssetId* texture : this->retainedTextures) {
		if (!textures.ready(*texture)) {
			return false;
		}
	}

	return true;
}

void PresentationMapObjectResource::store(MeshHandleAllocator& meshAllocator,
	MaterialHandleAllocator& materialAllocator, PresentationMaterialCache& sharedMaterials,
	PresentationTextureCache& textures, Renderer& renderer) {
	if (this->uploadComplete) {
		return;
	}

	const MapObjectGeometry& geometry = this->objectModel->geometry();

	if (geometry.vertices().empty() || geometry.sections().empty()) {
		this->uploadComplete = true;
		return;
	}

	const auto levels = geometry.detail_levels();
	std::vector<MeshLevel> sections(geometry.sections().size() * levels);
	for (const auto& section : geometry.sections()) {
		for (std::size_t lod = 0; lod < levels; ++lod) {
			const auto indices = geometry.section_indices(section, lod);
			sections[section.meshSection * levels + lod] = MeshLevel {
				.indices = std::as_bytes(indices),
				.indexCount = static_cast<std::uint32_t>(indices.size()),
				.firstVertex = section.firstVertex
			};
		}
	}
	const MeshData meshData(std::as_bytes(geometry.vertices()), sections, levels, MeshIndexType::unsigned16);
	MeshHandle mesh;
	std::vector<MaterialHandle> materials(this->objectModel->materials().size());
	bool meshStored = false;

	try {
		mesh = meshAllocator.allocate();
		renderer.store_mesh(mesh, meshData);
		meshStored = true;

		for (std::size_t index = 0; index < this->objectModel->materials().size(); ++index) {
			const MapObjectMaterial& material = this->objectModel->materials()[index];

			if (!material.texture1) {
				continue;
			}

			std::array<TextureHandle, 2> materialTextures {textures.find(*material.texture1), {}};

			if (material.texture2) {
				materialTextures[1] = textures.find(*material.texture2);
			}

			const auto layers = std::span(materialTextures).first(material.texture2 ? 2 : 1);
			const MaterialProperties
				properties {.shader = material.shader, .blendMode = material.blendMode, .flags = material.flags};
			materials[index] = sharedMaterials.retain(MaterialData(layers, {}, {}, properties), materialAllocator,
				renderer);
		}
	} catch (...) {
		for (const MaterialHandle material : materials) {
			if (material) {
				sharedMaterials.release(material, materialAllocator, renderer);
			}
		}

		if (meshStored) {
			renderer.remove_mesh(mesh);
		}

		if (mesh) {
			meshAllocator.release(mesh);
		}

		throw;
	}

	this->objectMesh = mesh;
	this->objectMaterials = std::move(materials);
	this->uploadComplete = true;
}

MeshHandle PresentationMapObjectResource::mesh() const noexcept {
	return this->objectMesh;
}

MaterialHandle PresentationMapObjectResource::material(const std::size_t index) const noexcept {
	return index < this->objectMaterials.size() ? this->objectMaterials[index] : MaterialHandle {};
}

bool PresentationMapObjectResource::stored() const noexcept {
	return this->uploadComplete;
}

void PresentationMapObjectResource::add_reference() noexcept {
	++this->references;
}

bool PresentationMapObjectResource::remove_reference() noexcept {
	return this->references != 0 && --this->references == 0;
}

}
