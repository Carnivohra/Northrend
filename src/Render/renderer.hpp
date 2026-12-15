#pragma once

#include "Render/frame.hpp"
#include "Render/Material/data.hpp"
#include "Render/Material/material.hpp"
#include "Render/Mesh/data.hpp"
#include "Render/Mesh/mesh.hpp"
#include "Render/Mesh/skin.hpp"
#include "Render/Texture/data.hpp"
#include "Render/Texture/blend.hpp"
#include "Render/Texture/texture.hpp"

#include <span>
#include <stdexcept>

namespace Northrend {

class Renderer {
public:
	virtual ~Renderer() = default;

	virtual void store_mesh(MeshHandle handle, const MeshData& data) = 0;
	virtual void replace_mesh(MeshHandle handle, const MeshData& data) {
		this->remove_mesh(handle);
		this->store_mesh(handle, data);
	}

	virtual void update_mesh_vertices(MeshHandle handle, const MeshData& data) {
		this->replace_mesh(handle, data);
	}

	[[nodiscard]] virtual bool bind_mesh_skin(MeshHandle, const MeshSkin&) {
		return false;
	}
	virtual void update_mesh_pose(MeshHandle, std::span<const Matrix4>) {
		throw std::logic_error("Renderer does not support skeletal poses");
	}

	virtual void store_mesh_effects(MeshHandle, std::span<const std::byte>) {}
	virtual void update_mesh_effects(MeshHandle, std::span<const std::byte>) {}
	virtual void remove_mesh(MeshHandle handle) = 0;
	virtual void store_material(MaterialHandle handle, const MaterialData& data) = 0;
	virtual void remove_material(MaterialHandle handle) = 0;
	virtual void store_texture(TextureHandle handle, const TextureData& data) = 0;
	virtual void store_texture(TextureHandle handle, const TextureBlendData& data) = 0;
	[[nodiscard]] virtual bool texture_ready(TextureHandle handle) const noexcept = 0;
	virtual void remove_texture(TextureHandle handle) = 0;
	virtual void remove_textures(std::span<const TextureHandle> handles) = 0;
	virtual void frame(const RenderFrame& frame) = 0;
	virtual void suspend() = 0;
};

}
