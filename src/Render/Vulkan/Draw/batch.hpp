#pragma once

#include "Math/matrix.hpp"
#include "Render/Material/data.hpp"
#include "Render/instances.hpp"
#include "Render/Vulkan/Draw/draw.hpp"
#include "Render/Vulkan/Draw/instance.hpp"

#include <volk.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace Northrend {

struct RenderFrame;
class VulkanBuffer;
class VulkanDevice;
class VulkanMesh;
class VulkanMeshStore;
class VulkanMaterialStore;
class VulkanMeshPipeline;

class VulkanDrawBatch final {
public:
	explicit VulkanDrawBatch(VulkanDevice& device) noexcept;
	~VulkanDrawBatch();

	VulkanDrawBatch(const VulkanDrawBatch&) = delete;
	VulkanDrawBatch& operator=(const VulkanDrawBatch&) = delete;

	void allocate(std::size_t count);
	void release() noexcept;
	[[nodiscard]] bool update(std::size_t imageIndex, const RenderFrame& frame, const VulkanMeshStore& meshes,
		const VulkanMaterialStore& materials, std::span<const std::uint8_t> occlusionVisibility,
		std::uint64_t occlusionRevision);
	void draw_world(VkCommandBuffer commandBuffer, std::size_t imageIndex, const VulkanMeshStore& meshes,
		const VulkanMaterialStore& materials, const VulkanMeshPipeline& pipeline) const noexcept;
	void draw_wmo(VkCommandBuffer commandBuffer, std::size_t imageIndex, const VulkanMeshStore& meshes,
		const VulkanMaterialStore& materials, VulkanMeshPipeline& pipeline) const noexcept;
	void draw_doodads(VkCommandBuffer commandBuffer, std::size_t imageIndex, const VulkanMeshStore& meshes,
		const VulkanMaterialStore& materials, VulkanMeshPipeline& pipeline,
		std::span<const InstancedSection> sections) const noexcept;

	[[nodiscard]] std::uint64_t world_version() const noexcept {
		return worldVersion;
	}

	[[nodiscard]] std::uint64_t visible_version() const noexcept {
		return visibleVersion;
	}

	[[nodiscard]] std::uint64_t group_version() const noexcept {
		return groupVersion;
	}
#ifdef NORTHREND_GPU_PROFILING
	static void log_doodads(const VulkanMeshStore& meshes, const RenderInstanceGroups& groups);
#endif

private:
	struct TransformedState final {
		std::optional<MaterialProperties> properties;
		MaterialHandle material;
	};

	struct WorldGroup final {
		MaterialHandle material;
		std::uint32_t firstCommand;
		std::uint32_t commandCount;
		TerrainShading shading;
	};

	struct IndexBatch {
		std::vector<VulkanInstanceDraw> instances;
		std::vector<VulkanDraw> visible;
		std::vector<VulkanDraw> world;
		std::vector<WorldGroup> groups;
	};

	struct TransformRange {
		std::size_t first = std::numeric_limits<std::size_t>::max();
		std::size_t end = 0;
		void include(std::size_t begin, std::size_t limit) noexcept;

		[[nodiscard]] bool empty() const noexcept {
			return first >= end;
		}
	};

	struct ImageBuffers {
		std::unique_ptr<VulkanBuffer> transformBuffer;
		std::unique_ptr<VulkanBuffer> indirectBuffer;
		std::unique_ptr<VulkanBuffer> groupTransforms;
		std::uint64_t groupsRevision = 0;
		std::uint64_t groupVersion = 0;
		std::uint64_t worldVersion = 0;
		std::uint64_t visibleVersion = 0;
		TransformRange pendingTransforms;
	};

	struct InstanceKey {
		std::uint64_t instances, meshes, materials;
		bool operator==(const InstanceKey&) const = default;
	};

	struct Dependencies {
		std::optional<InstanceKey> source;
		InstanceKey used {};
	};

	struct VisibilityKey {
		InstanceKey source;
		std::uint64_t visibility, occlusion;
		bool operator==(const VisibilityKey&) const = default;
	};

	struct WorldKey {
		std::uint64_t sections, meshes, materials;
		std::optional<std::uint64_t> instances;
		std::uint64_t visibility;
		bool operator==(const WorldKey&) const = default;
	};

	[[nodiscard]] IndexBatch& index_batch(const VulkanMesh& mesh) noexcept;
	void prepare_instances(const RenderFrame& frame, const VulkanMeshStore& meshes,
		const VulkanMaterialStore& materials);
	void prepare_world(const RenderFrame& frame, const VulkanMeshStore& meshes);
	void upload(std::unique_ptr<VulkanBuffer>& buffer, std::span<const std::byte> bytes, VkBufferUsageFlags usage,
		VkDeviceSize offset = 0);
	static constexpr std::uint32_t DirectRangeLimit = 4;
	static constexpr VkDeviceSize InitialCapacity = 64ULL * 1024ULL;

	[[nodiscard]] static VkDeviceSize capacity(VkDeviceSize current, VkDeviceSize required);
	static void build_groups(std::vector<VulkanDraw>& draws, std::vector<WorldGroup>& groups,
		std::vector<VkDrawIndexedIndirectCommand>& commands);
	static void sort_instances(std::vector<VulkanInstanceDraw>& instances);
	static void build_instances(const std::vector<VulkanInstanceDraw>& instances, const RenderFrame& frame,
		std::span<const std::uint8_t> occlusionVisibility, std::vector<VulkanDraw>& draws,
		std::vector<Matrix4>& transforms, TransformRange& changed);
	void draw_world_groups(VkCommandBuffer commandBuffer, const std::vector<WorldGroup>& groups,
		const ImageBuffers& source, const VulkanMaterialStore& materials, const VulkanMeshPipeline& pipeline,
		MaterialHandle& boundMaterial, std::optional<TerrainShading>& shading) const noexcept;
	static void draw_transformed_group(VkCommandBuffer commandBuffer, std::span<const VulkanDraw> draws,
		const VulkanMaterialStore& materials, VulkanMeshPipeline& pipeline, TransformedState& state) noexcept;

	VulkanDevice& device;
	std::vector<ImageBuffers> images;
	// Within a mesh page, 16-bit indices precede 32-bit indices in submission order.
	std::vector<std::array<IndexBatch, 2>> pages;
	std::vector<VkDrawIndexedIndirectCommand> worldRanges;
	std::vector<Matrix4> transforms;
	Dependencies instanceResources, sectionResources, groupResources;
	std::uint64_t groupVersion = 0;
	std::optional<VisibilityKey> visibilityKey;
	std::optional<WorldKey> worldKey;
	std::uint64_t worldVersion = 0;
	std::uint64_t visibleVersion = 0;
	bool hasWorldInstances = false;
	bool needsIndirect = false;
#ifdef NORTHREND_GPU_PROFILING
	std::uint64_t worldDrawCalls = 0;
	std::uint64_t worldTriangles = 0;
#endif
};

}
