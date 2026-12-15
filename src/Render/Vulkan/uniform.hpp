#pragma once

#include "Math/matrix.hpp"
#include "Render/Vulkan/buffer.hpp"

#include <volk.h>

#include <array>
#include <memory>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace Northrend {

struct RenderFrame;
class VulkanDevice;

class VulkanFrameUniform final {
public:
	static constexpr VkClearColorValue HorizonColor {.float32 = {0.28F, 0.39F, 0.49F, 1.0F}};
	VulkanFrameUniform(VulkanDevice& device, VkExtent2D extent, VkSurfaceTransformFlagBitsKHR transform,
		std::size_t imageCount, bool displayBlend);
	~VulkanFrameUniform();

	VulkanFrameUniform(const VulkanFrameUniform&) = delete;
	VulkanFrameUniform& operator=(const VulkanFrameUniform&) = delete;

	[[nodiscard]] const Matrix4& update(std::size_t imageIndex, const RenderFrame& frame);
	void bind(VkCommandBuffer commandBuffer, VkPipelineLayout pipelineLayout, std::size_t imageIndex) const noexcept;

	[[nodiscard]] VkDescriptorSetLayout descriptor_layout() const noexcept;

private:
	void create_layout();
	void create_descriptors(std::size_t imageCount);
	void destroy() noexcept;

	VulkanDevice& device;
	VkDescriptorSetLayout descriptorLayout = VK_NULL_HANDLE;
	VkDescriptorPool descriptorPool = VK_NULL_HANDLE;

	struct Buffer {
		std::unique_ptr<VulkanBuffer> buffer;
		void* mapped = nullptr;
		std::uint64_t uploadRevision = 0;
	};

	struct Data {
		Matrix4 viewProjection;
		std::array<float, 4> directionAmbient;
		std::array<float, 4> colorIntensity;
		std::array<float, 4> eye;
		VkClearColorValue horizon = HorizonColor;
		std::array<float, 4> right, up;
	};

	static_assert(offsetof(Data, directionAmbient) == 64 && offsetof(Data, colorIntensity) == 80 &&
		offsetof(Data, eye) == 96 && offsetof(Data, horizon) == 112 && sizeof(Data) == 160);

	std::vector<Buffer> buffers;
	std::vector<VkDescriptorSet> descriptorSets;
	Data data {};
	float aspect;
	Matrix4 surfaceMatrix;
	bool rotateProjection;
	std::uint64_t cameraRevision = 0;
	std::uint64_t lightRevision = 0;
	std::uint64_t uploadRevision = 0;
	bool initialized = false;
};

}
