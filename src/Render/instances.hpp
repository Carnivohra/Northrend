#pragma once

#include "Render/instance.hpp"

#include <vector>

namespace Northrend {

struct InstancedSection final {
	// Sorted after native cutouts, keeping all depth-writing impostor draws together.
	static constexpr std::uint32_t ImpostorPipeline = 4;
	MeshHandle mesh;
	MaterialHandle material;
	std::uint32_t section;
	std::uint32_t first = 0;
	std::uint32_t count = 0;
	std::uint8_t level = 0;
	std::uint32_t pipelineKey = 0;
};

struct RenderInstanceGroups final {
	std::vector<Matrix4> transforms;
	std::vector<InstancedSection> opaque;
	std::vector<InstancedSection> blended;
	std::uint64_t revision = 0;
};

}
