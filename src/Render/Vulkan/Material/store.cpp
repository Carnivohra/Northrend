#include "Render/Vulkan/Material/store.hpp"

#include "Render/Vulkan/descriptor.hpp"
#include "Render/Vulkan/result.hpp"
#include "Render/Vulkan/device.hpp"
#include "Render/Vulkan/Texture/store.hpp"
#include "Render/Vulkan/Texture/texture.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>

namespace Northrend {

VulkanMaterialStore::VulkanMaterialStore(VulkanDevice& device, const VulkanTextureStore& textures) :
	device(device), textures(textures),
	emptyEffects(device, 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) {
	try {
		const std::array<VkDescriptorSetLayoutBinding, 4> bindings {
			VkDescriptorSetLayoutBinding {
				.binding = 0,
				.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
				.descriptorCount = MaximumTextures,
				.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
				.pImmutableSamplers = nullptr
			},
			VkDescriptorSetLayoutBinding {
				.binding = 1,
				.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
				.descriptorCount = 1,
				.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
				.pImmutableSamplers = nullptr
			},
			VkDescriptorSetLayoutBinding {
				.binding = 2,
				.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
				.descriptorCount = 1,
				.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
				.pImmutableSamplers = nullptr
			},
			{3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr}
		};
		const VkDescriptorSetLayoutCreateInfo layoutInfo {
			.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
			.pNext = nullptr,
			.flags = 0,
			.bindingCount = static_cast<std::uint32_t>(bindings.size()),
			.pBindings = bindings.data()
		};
		check_vulkan(vkCreateDescriptorSetLayout(this->device.handle(), &layoutInfo, nullptr, &this->descriptorLayout),
			"Failed to create the Vulkan material descriptor layout");

		VkSamplerCreateInfo samplerInfo {
			.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
			.pNext = nullptr,
			.flags = 0,
			.magFilter = VK_FILTER_LINEAR,
			.minFilter = VK_FILTER_LINEAR,
			.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR,
			.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT,
			.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT,
			.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT,
			.mipLodBias = 0.0F,
			.anisotropyEnable = VK_FALSE,
			.maxAnisotropy = 1.0F,
			.compareEnable = VK_FALSE,
			.compareOp = VK_COMPARE_OP_ALWAYS,
			.minLod = 0.0F,
			.maxLod = VK_LOD_CLAMP_NONE,
			.borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK,
			.unnormalizedCoordinates = VK_FALSE
		};
		for (unsigned wrap = 0; wrap < samplers.size(); ++wrap) {
			samplerInfo.addressModeU = wrap & 1 ? VK_SAMPLER_ADDRESS_MODE_REPEAT :
												  VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
			samplerInfo.addressModeV = wrap & 2 ? VK_SAMPLER_ADDRESS_MODE_REPEAT :
												  VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
			check_vulkan(vkCreateSampler(device.handle(), &samplerInfo, nullptr, &samplers[wrap]),
				"Failed to create Vulkan texture sampler");
		}
	} catch (...) {
		this->destroy();
		throw;
	}
}

VulkanMaterialStore::~VulkanMaterialStore() {
	this->destroy();
}

std::size_t VulkanMaterialStore::available_pool() {
	for (std::size_t i = 0; i < this->pools.size(); ++i) {
		if (this->pools[i].used < MaterialsPerPool) {
			return i;
		}
	}

	this->pools.reserve(this->pools.size() + 1);
	const VkDescriptorPoolSize sizes[] {
		{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, MaterialsPerPool * (MaximumTextures + 2)},
		{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, MaterialsPerPool}
	};
	const VkDescriptorPoolCreateInfo poolInfo {
		.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
		.pNext = nullptr,
		.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT,
		.maxSets = MaterialsPerPool,
		.poolSizeCount = 2,
		.pPoolSizes = sizes
	};
	VkDescriptorPool handle;
	check_vulkan(vkCreateDescriptorPool(this->device.handle(), &poolInfo, nullptr, &handle),
		"Failed to create the Vulkan material descriptor pool");

	this->pools.push_back({handle, 0});
	return this->pools.size() - 1;
}

void VulkanMaterialStore::store(const MaterialHandle handle, const MaterialData& data, VkDescriptorBufferInfo effects) {
	if (!handle || data.textures().empty() || data.textures().size() > MaximumTextures) {
		throw std::invalid_argument("Vulkan material data is invalid");
	}

	const std::uint64_t rawIndex = handle.id() - 1;

	if (rawIndex >= std::numeric_limits<std::size_t>::max()) {
		throw std::overflow_error("Material handle exceeds the Vulkan material capacity");
	}

	const std::size_t index = static_cast<std::size_t>(rawIndex);

	if (this->materials.size() <= index) {
		handleRevisions.resize(index + 1);
		this->materialPools.resize(index + 1);
		this->materialProperties.resize(index + 1);
		this->materials.resize(index + 1, VK_NULL_HANDLE);
	}

	if (this->materials[index] != VK_NULL_HANDLE) {
		throw std::invalid_argument("A Vulkan material already exists for this handle");
	}

	const auto pool = this->available_pool();
	const VkDescriptorSetAllocateInfo allocateInfo {
		.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
		.pNext = nullptr,
		.descriptorPool = this->pools[pool].handle,
		.descriptorSetCount = 1,
		.pSetLayouts = &this->descriptorLayout
	};
	VkDescriptorSet descriptorSet = VK_NULL_HANDLE;
	check_vulkan(vkAllocateDescriptorSets(this->device.handle(), &allocateInfo, &descriptorSet),
		"Failed to allocate a Vulkan material descriptor set");

	try {
		std::array<VkDescriptorImageInfo, MaximumTextures> images;
		const VulkanTexture* fallback = this->textures.find(data.textures().front());

		if (!fallback) {
			throw std::runtime_error("Vulkan material references a missing texture");
		}

		images.fill(VkDescriptorImageInfo {
			.sampler = samplers[3],
			.imageView = fallback->view(),
			.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
		});

		for (std::size_t texture = 0; texture < data.textures().size(); ++texture) {
			const VulkanTexture* image = this->textures.find(data.textures()[texture]);

			if (!image) {
				throw std::runtime_error("Vulkan material references a missing texture");
			}

			const auto properties = data.properties();
			const unsigned stage = properties.indexedTextures || !texture ? 0 : 1;
			images[texture].sampler = samplers[(properties.wrap >> (stage * 2)) & 3];
			images[texture].imageView = image->view(data.properties().blendMode == 1);
		}

		const VulkanTexture* alpha = data.alpha() ? this->textures.find(data.alpha()) : fallback;
		const VulkanTexture* blended = data.blended() ? this->textures.find(data.blended()) : fallback;

		if (!alpha || !blended) {
			throw std::runtime_error("Vulkan material references a missing alpha texture");
		}

		const VkDescriptorImageInfo alphaImage {
			.sampler = samplers[0],
			.imageView = alpha->view(),
			.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
		};
		const VkDescriptorImageInfo blendedImage {
			.sampler = samplers[0],
			.imageView = blended->view(),
			.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
		};
		if (!effects.buffer) {
			if (data.effects()) {
				throw std::invalid_argument("Material references missing mesh effects");
			}
			effects = {emptyEffects.handle(), 0, emptyEffects.size()};
		}
		const std::array<VkWriteDescriptorSet, 4> writes {
			buffer_descriptor_write(descriptorSet, 3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, effects),
			image_descriptor_write(descriptorSet, 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, images.data(),
				MaximumTextures),
			image_descriptor_write(descriptorSet, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &alphaImage),
			image_descriptor_write(descriptorSet, 2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &blendedImage)
		};
		vkUpdateDescriptorSets(this->device.handle(), static_cast<std::uint32_t>(writes.size()), writes.data(), 0,
			nullptr);
	} catch (...) {
		vkFreeDescriptorSets(this->device.handle(), this->pools[pool].handle, 1, &descriptorSet);
		throw;
	}

	++this->pools[pool].used;
	this->materialPools[index] = pool;
	this->materials[index] = descriptorSet;
	this->materialProperties[index] = data.properties();
	this->materialProperties[index].textureCount = static_cast<std::uint32_t>(data.textures().size());
	handleRevisions[index] = ++this->currentRevision;
}

void VulkanMaterialStore::erase(const MaterialHandle handle, const std::uint64_t retirementSerial) {
	if (!handle) {
		return;
	}

	const std::uint64_t index = handle.id() - 1;

	if (index >= this->materials.size() || this->materials[static_cast<std::size_t>(index)] == VK_NULL_HANDLE) {
		return;
	}

	VkDescriptorSet& material = this->materials[static_cast<std::size_t>(index)];
	this->retired.push_back({retirementSerial, this->materialPools[index], material});
	material = VK_NULL_HANDLE;
	this->materialProperties[static_cast<std::size_t>(index)] = {};
	handleRevisions[index] = ++this->currentRevision;
}

void VulkanMaterialStore::collect(const std::uint64_t completedSerial) noexcept {
	std::erase_if(this->retired, [this, completedSerial](const auto& entry) {
		if (entry.serial > completedSerial) {
			return false;
		}

		auto& pool = this->pools[entry.pool];
		vkFreeDescriptorSets(this->device.handle(), pool.handle, 1, &entry.set);
		--pool.used;
		return true;
	});
}

void VulkanMaterialStore::bind(const VkCommandBuffer commandBuffer, const VkPipelineLayout pipelineLayout,
	const MaterialHandle handle) const noexcept {
	if (!handle || handle.id() - 1 >= this->materials.size()) {
		return;
	}

	const VkDescriptorSet material = this->materials[static_cast<std::size_t>(handle.id() - 1)];

	if (material != VK_NULL_HANDLE) {
		vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout, 1, 1, &material, 0,
			nullptr);
	}
}

VkDescriptorSetLayout VulkanMaterialStore::descriptor_layout() const noexcept {
	return this->descriptorLayout;
}

std::uint64_t VulkanMaterialStore::revision() const noexcept {
	return this->currentRevision;
}

MaterialProperties VulkanMaterialStore::properties(const MaterialHandle handle) const noexcept {
	if (!handle || handle.id() - 1 >= this->materialProperties.size()) {
		return {};
	}

	return this->materialProperties[static_cast<std::size_t>(handle.id() - 1)];
}

void VulkanMaterialStore::destroy() noexcept {
	this->retired.clear();
	this->materialProperties.clear();

	for (auto& sampler : samplers) {
		vkDestroySampler(device.handle(), sampler, nullptr);
		sampler = VK_NULL_HANDLE;
	}

	for (const auto& pool : this->pools) {
		vkDestroyDescriptorPool(this->device.handle(), pool.handle, nullptr);
	}

	this->pools.clear();

	if (this->descriptorLayout != VK_NULL_HANDLE) {
		vkDestroyDescriptorSetLayout(this->device.handle(), this->descriptorLayout, nullptr);
		this->descriptorLayout = VK_NULL_HANDLE;
	}
}

}
