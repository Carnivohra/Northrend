#pragma once

#include "Render/Material/data.hpp"
#include "Render/Material/material.hpp"

#include "Render/Vulkan/buffer.hpp"

#include <array>
#include <volk.h>

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace Northrend {

class VulkanDevice;
class VulkanTextureStore;

class VulkanMaterialStore final {
public:
	static constexpr std::size_t MaximumTextures = MaterialData::MaximumTextures;

	VulkanMaterialStore(VulkanDevice& device, const VulkanTextureStore& textures);
	~VulkanMaterialStore();

	VulkanMaterialStore(const VulkanMaterialStore&) = delete;
	VulkanMaterialStore& operator=(const VulkanMaterialStore&) = delete;

	void store(MaterialHandle handle, const MaterialData& data, VkDescriptorBufferInfo effects);
	void erase(MaterialHandle handle, std::uint64_t retirementSerial);
	void collect(std::uint64_t completedSerial) noexcept;
	void bind(VkCommandBuffer commandBuffer, VkPipelineLayout pipelineLayout, MaterialHandle handle) const noexcept;
	[[nodiscard]] std::uint64_t revision() const noexcept;

	[[nodiscard]] std::uint64_t revision(MaterialHandle handle) const noexcept {
		const auto id = handle.id();
		return id != 0 && id <= handleRevisions.size() ? handleRevisions[id - 1] : 0;
	}

	[[nodiscard]] MaterialProperties properties(MaterialHandle handle) const noexcept;
	[[nodiscard]] VkDescriptorSetLayout descriptor_layout() const noexcept;

private:
	void destroy() noexcept;

	struct Pool {
		VkDescriptorPool handle;
		std::size_t used;
	};

	struct Retired {
		std::uint64_t serial;
		std::size_t pool;
		VkDescriptorSet set;
	};

	[[nodiscard]] std::size_t available_pool();
	static constexpr std::size_t MaterialsPerPool = 256;

	VulkanDevice& device;
	const VulkanTextureStore& textures;
	std::vector<VkDescriptorSet> materials;
	std::vector<MaterialProperties> materialProperties;
	std::vector<std::uint64_t> handleRevisions;
	std::uint64_t currentRevision = 0;
	std::vector<Retired> retired;
	std::vector<std::size_t> materialPools;
	VkDescriptorSetLayout descriptorLayout = VK_NULL_HANDLE;
	std::vector<Pool> pools;
	VulkanBuffer emptyEffects;
	std::array<VkSampler, 4> samplers {};
};

}
