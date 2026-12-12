#pragma once

#include "Render/camera.hpp"
#include "Render/Cluster/occlusion.hpp"
#include "Render/Cluster/instance.hpp"
#include "Render/instances.hpp"
#include "Render/light.hpp"
#include "Render/sections.hpp"

#include <cstdint>
#include <span>

namespace Northrend {

struct RenderFrame final {
	std::span<const RenderInstance> instances;
	std::span<const std::uint8_t> instanceVisibility;
	std::span<const RenderClusterInstance> clusters;
	std::span<const std::uint32_t> clusterReferences;
	std::span<const RenderSections> sections;
	std::uint64_t instancesRevision;
	std::uint64_t visibilityRevision;
	std::uint64_t clustersRevision;
	std::uint64_t sectionsRevision;
	ClusterOcclusion& occlusion;
	const RenderInstanceGroups& groups;
	const Camera& camera;
	const Matrix4& view;
	std::uint64_t cameraRevision;
	const DirectionalLight& light;
};

}
