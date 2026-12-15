#include "Presentation/Map/Object/resource.hpp"

#include "Presentation/Material/cache.hpp"
#include "Presentation/Map/Object/effects.hpp"
#include "World/Map/Object/geometry.hpp"
#include "World/Map/Object/material.hpp"
#include "World/Map/Object/asset.hpp"
#include "Presentation/Texture/cache.hpp"
#include "Render/Material/allocator.hpp"
#include "Render/Material/data.hpp"
#include "Render/Mesh/allocator.hpp"
#include "Render/Mesh/data.hpp"
#include "Render/renderer.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <span>
#include <utility>

namespace Northrend {

struct PresentationMapObjectResource::Animation {
	std::vector<Matrix4> bones;
	std::vector<MeshVertex> vertices;
	std::optional<MeshData> fallback;
	M2Animation::PoseMatrices previous;
	std::optional<MapObjectEffects> effects;

	Animation(const MapObjectAsset& model, const MeshData& mesh, MeshHandle handle, Renderer& renderer) {
		const auto& clip = model.animation;
		if (clip.billboards || !clip.layers.empty()) {
			effects.emplace(clip);
			renderer.store_mesh_effects(handle, effects->data());
		}

		if (clip.bones.empty() || clip.billboards) {
			return;
		}

		const MeshSkin skin {
			model.geometry().vertices(), clip.influences, clip.vertexInfluences,
			std::min(clip.bones.size(), MeshSkin::MaximumBones)
		};

		if (renderer.bind_mesh_skin(handle, skin)) {
			bones.resize(skin.boneCount);
		} else {
			vertices.resize(skin.vertices.size());
			fallback.emplace(std::as_bytes(std::span(vertices)), mesh.levels(), mesh.level_count(), mesh.index_type());
		}
	}

	void update(const MapObjectAsset& model, MeshHandle handle, std::uint64_t time, Renderer& renderer) {
		if (effects) {
			renderer.update_mesh_effects(handle, effects->sample(model.animation, time));
		}

		if (!fallback && bones.empty()) {
			return;
		}

		if (!fallback) {
			model.animation.sample_bones(time, bones);
			renderer.update_mesh_pose(handle, bones);
			return;
		}

		if (model.animation.update_pose(model.geometry().vertices(), vertices, time, previous)) {
			try {
				renderer.update_mesh_vertices(handle, *fallback);
			} catch (...) {
				previous.clear();
				throw;
			}
		}
	}
};

PresentationMapObjectResource::~PresentationMapObjectResource() = default;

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
	if (impostorMaterial) {
		sharedMaterials.release(impostorMaterial, materialAllocator, renderer);
		impostorMaterial = {};
	}

	if (impostorMesh) {
		renderer.remove_mesh(impostorMesh);
		meshAllocator.release(impostorMesh);
		impostorMesh = {};
	}

	for (auto* handle : {&impostorColor, &impostorSurface}) {
		if (*handle) {
			textures.remove(*handle, renderer);
			*handle = {};
		}
	}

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
	this->animation.reset();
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

	for (const auto& section : geometry.distant_sections()) {
		sections.push_back(MeshLevel {
			.indices = std::as_bytes(geometry.section_indices(section, 0)),
			.indexCount = section.indexCount,
			.firstVertex = section.firstVertex
		});
	}

	const MeshData meshData(std::as_bytes(geometry.vertices()), sections, levels, MeshIndexType::unsigned16);
	MeshHandle mesh;
	const auto sourceMaterials = this->objectModel->materials();
	std::vector<MaterialHandle> materials(sourceMaterials.size() + geometry.texture_palettes().size());
	std::vector<bool> used;

	if (!geometry.texture_palettes().empty()) {
		used.resize(sourceMaterials.size());

		for (const auto& section : geometry.sections()) {
			if (section.material < used.size()) {
				used[section.material] = true;
			}
		}
	}

	bool meshStored = false;

	try {
		mesh = meshAllocator.allocate();
		renderer.store_mesh(mesh, meshData);
		meshStored = true;

		if (this->objectModel->animation.active()) {
			this->animation = std::make_unique<Animation>(*this->objectModel, meshData, mesh, renderer);
		}

		const auto skin = animation && animation->effects ? animation->effects->skin() : 0U;
		for (std::size_t index = 0; index < sourceMaterials.size(); ++index) {
			const MapObjectMaterial& material = sourceMaterials[index];

			if (!material.texture1 || (!used.empty() && !used[index])) {
				continue;
			}

			std::array<TextureHandle, 2> materialTextures {textures.find(*material.texture1), {}};

			if (material.texture2) {
				materialTextures[1] = textures.find(*material.texture2);
			}

			const auto layers = std::span(materialTextures).first(material.texture2 ? 2 : 1);
			const MaterialProperties properties {
				.shader = material.shader,
				.blendMode = material.blendMode,
				.flags = material.flags,
				.layer = material.layer,
				.skin = skin,
				.wrap = material.wrap
			};
			materials[index] = sharedMaterials.retain(MaterialData(layers, {}, {}, properties,
														  material.layer || skin ? mesh : MeshHandle {}),
				materialAllocator, renderer);
		}

		std::array<TextureHandle, MaterialData::MaximumTextures> handles;
		std::size_t index = sourceMaterials.size();

		for (const auto& palette : geometry.texture_palettes()) {
			for (std::size_t slot = 0; slot < palette.size(); ++slot) {
				handles[slot] = textures.find(*sourceMaterials[palette[slot]].texture1);
			}

			const auto& source = sourceMaterials[palette.front()];
			const MaterialProperties properties {
				.shader = source.shader,
				.blendMode = source.blendMode,
				.flags = source.flags,
				.indexedTextures = 1,
				.skin = skin,
				.wrap = source.wrap
			};
			const MaterialData data {
				std::span(handles).first(palette.size()), {}, {}, properties, skin ? mesh : MeshHandle {}
			};
			materials[index++] = sharedMaterials.retain(data, materialAllocator, renderer);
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

	if (const auto& proxy = this->objectModel->impostor; proxy && proxy->radius > 0) {
		MeshHandle quad;
		bool uploaded = false;

		try {
			const auto texture = [&](const auto& pixels, TextureFormat format) {
				const std::array mips {std::as_bytes(std::span(pixels))};
				return textures.store(TextureData(format, ObjectImpostor::Width, ObjectImpostor::Height, mips),
					renderer);
			};
			impostorColor = texture(proxy->color, TextureFormat::bgra8Srgb);
			impostorSurface = texture(proxy->surface, TextureFormat::rgba8Unorm);
			std::array<MeshVertex, 4> corners {};

			for (unsigned i = 0; i < corners.size(); ++i) {
				corners[i].position = proxy->center;
				corners[i].textureCoordinates = {proxy->radius * (i & 1 ? 1 : -1), proxy->radius * (i & 2 ? 1 : -1)};
			}

			constexpr std::array<std::uint16_t, 6> indices {0, 1, 2, 1, 3, 2};
			const std::array levels {MeshLevel {.indices = std::as_bytes(std::span(indices)), .indexCount = 6}};
			quad = meshAllocator.allocate();
			renderer.store_mesh(quad,
				MeshData(std::as_bytes(std::span(corners)), levels, 1, MeshIndexType::unsigned16));
			uploaded = true;
			const std::array images {impostorColor, impostorSurface};
			impostorMaterial = sharedMaterials.retain(
				MaterialData(images, {}, {},
					MaterialProperties {.shader = MaterialProperties::Impostor, .blendMode = 1, .flags = 4U}),
				materialAllocator, renderer);
			impostorMesh = quad;
		} catch (...) {
			if (uploaded) {
				renderer.remove_mesh(quad);
			}

			if (quad) {
				meshAllocator.release(quad);
			}

			if (impostorSurface) {
				textures.remove(impostorSurface, renderer);
			}

			if (impostorColor) {
				textures.remove(impostorColor, renderer);
			}

			impostorSurface = {};
			impostorColor = {};
		}
	}

	this->objectMesh = mesh;
	this->objectMaterials = std::move(materials);
	this->uploadComplete = true;
}

void PresentationMapObjectResource::animate(const std::uint64_t time, Renderer& renderer) {
	if (this->animation && this->objectMesh) {
		this->animation->update(*this->objectModel, this->objectMesh, time, renderer);
	}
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
