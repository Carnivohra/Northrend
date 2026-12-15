#pragma once

#include "Render/Material/material.hpp"
#include "Render/Mesh/mesh.hpp"
#include "Render/Texture/texture.hpp"

#include <cstddef>
#include <memory>
#include <vector>

namespace Northrend {

class MaterialHandleAllocator;
class MeshHandleAllocator;
class AssetId;
class MapObjectAsset;
class PresentationMaterialCache;
class PresentationTextureCache;
class Renderer;

class PresentationMapObjectResource final {
public:
	~PresentationMapObjectResource();
	explicit PresentationMapObjectResource(std::shared_ptr<const MapObjectAsset> model) noexcept;

	PresentationMapObjectResource(const PresentationMapObjectResource&) = delete;
	PresentationMapObjectResource& operator=(const PresentationMapObjectResource&) = delete;

	void animate(std::uint64_t time, Renderer& renderer);
	void retain(PresentationTextureCache& textures, Renderer& renderer);
	void release(MeshHandleAllocator& meshAllocator, MaterialHandleAllocator& materialAllocator,
		PresentationMaterialCache& sharedMaterials, PresentationTextureCache& textures, Renderer& renderer);
	[[nodiscard]] bool ready(const PresentationTextureCache& textures) const;
	void store(MeshHandleAllocator& meshAllocator, MaterialHandleAllocator& materialAllocator,
		PresentationMaterialCache& sharedMaterials, PresentationTextureCache& textures, Renderer& renderer);

	[[nodiscard]] const std::shared_ptr<const MapObjectAsset>& model() const noexcept {
		return objectModel;
	}

	[[nodiscard]] MeshHandle impostor_mesh() const noexcept {
		return impostorMesh;
	}

	[[nodiscard]] MaterialHandle impostor_material() const noexcept {
		return impostorMaterial;
	}

	[[nodiscard]] MeshHandle mesh() const noexcept;
	[[nodiscard]] MaterialHandle material(std::size_t index) const noexcept;
	[[nodiscard]] bool stored() const noexcept;
	void add_reference() noexcept;
	[[nodiscard]] bool remove_reference() noexcept;

private:
	std::shared_ptr<const MapObjectAsset> objectModel;
	struct Animation;
	std::unique_ptr<Animation> animation;
	std::vector<const AssetId*> retainedTextures;
	std::vector<MaterialHandle> objectMaterials;
	MeshHandle objectMesh, impostorMesh;
	MaterialHandle impostorMaterial;
	TextureHandle impostorColor, impostorSurface;
	std::size_t references = 0;
	bool texturesRetained = false;
	bool uploadComplete = false;
};

}
