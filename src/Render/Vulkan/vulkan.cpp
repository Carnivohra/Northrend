#include "Render/Vulkan/vulkan.hpp"

#include "Backend/Window/window.hpp"
#include "Render/Vulkan/device.hpp"
#include "Render/Vulkan/uniform.hpp"
#include "Render/Vulkan/instance.hpp"
#include "Render/Vulkan/Material/store.hpp"
#include "Render/Vulkan/Mesh/store.hpp"
#include "Render/Vulkan/Platform/Surface/extension.hpp"
#include "Render/Vulkan/surface.hpp"
#include "Render/Vulkan/swapchain.hpp"
#include "Render/Vulkan/Texture/store.hpp"

#include <volk.h>

#include <memory>

namespace Northrend {

VulkanRenderer::VulkanRenderer(const Window& window) {
	const NativeWindowHandle nativeHandle = window.native_handle();
	const char* platformExtension = VulkanPlatform::surface_extension(nativeHandle);

	this->instance = std::make_unique<VulkanInstance>(platformExtension);
	this->surface = std::make_unique<VulkanSurface>(*this->instance, nativeHandle);
	this->device = std::make_unique<VulkanDevice>(this->instance->handle(), this->surface->handle());
	this->meshes = std::make_unique<VulkanMeshStore>(*this->device);
	this->textures = std::make_unique<VulkanTextureStore>(*this->device);
	this->materials = std::make_unique<VulkanMaterialStore>(*this->device, *this->textures);
	this->swapchain = std::make_unique<VulkanSwapchain>(*this->device, *this->meshes, *this->materials, *this->textures,
		this->surface->handle(), window, VulkanFrameUniform::HorizonColor);
}

VulkanRenderer::~VulkanRenderer() = default;

void VulkanRenderer::store_mesh(const MeshHandle handle, const MeshData& data) {
	this->meshes->store(handle, data);
}

void VulkanRenderer::replace_mesh(MeshHandle handle, const MeshData& data) {
	this->meshes->replace(handle, data, this->swapchain->retirement_serial());
}

void VulkanRenderer::update_mesh_vertices(MeshHandle handle, const MeshData& data) {
	this->meshes->update_vertices(handle, data.vertices());
}

bool VulkanRenderer::bind_mesh_skin(MeshHandle handle, const MeshSkin& skin) {
	return this->meshes->bind_skin(handle, skin);
}

void VulkanRenderer::update_mesh_pose(MeshHandle handle, std::span<const Matrix4> bones) {
	this->meshes->update_pose(handle, bones);
}

void VulkanRenderer::store_mesh_effects(MeshHandle handle, std::span<const std::byte> data) {
	meshes->store_effects(handle, data);
}

void VulkanRenderer::update_mesh_effects(MeshHandle handle, std::span<const std::byte> data) {
	meshes->update_effects(handle, data);
}

void VulkanRenderer::remove_mesh(const MeshHandle handle) {
	this->meshes->erase(handle, this->swapchain->retirement_serial());
}

void VulkanRenderer::store_material(const MaterialHandle handle, const MaterialData& data) {
	this->materials->store(handle, data, meshes->effects(data.effects()));
}

void VulkanRenderer::remove_material(const MaterialHandle handle) {
	this->materials->erase(handle, this->swapchain->retirement_serial());
}

void VulkanRenderer::store_texture(const TextureHandle handle, const TextureData& data) {
	this->textures->store(handle, data);
}

void VulkanRenderer::store_texture(const TextureHandle handle, const TextureBlendData& data) {
	this->swapchain->store_texture(handle, data);
}

bool VulkanRenderer::texture_ready(const TextureHandle handle) const noexcept {
	return this->swapchain->texture_ready(handle);
}

void VulkanRenderer::remove_texture(const TextureHandle handle) {
	this->swapchain->cancel_texture(handle);
	this->textures->erase(handle, this->swapchain->retirement_serial());
}

void VulkanRenderer::remove_textures(const std::span<const TextureHandle> handles) {
	for (const TextureHandle handle : handles) {
		this->swapchain->cancel_texture(handle);
	}

	this->textures->erase(handles, this->swapchain->retirement_serial());
}

void VulkanRenderer::frame(const RenderFrame& frame) {
	this->swapchain->render(frame);
}

void VulkanRenderer::suspend() noexcept {
	if (this->swapchain) {
		this->swapchain->suspend();
	}
}

}
