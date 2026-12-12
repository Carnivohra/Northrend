#pragma once

#include "Render/sections.hpp"

#include <cstdint>

namespace Northrend {

struct VulkanDraw final {
	std::uint32_t indexCount;
	std::uint32_t firstIndex;
	std::int32_t vertexOffset;
	std::uint32_t firstInstance;
	std::uint32_t instanceCount;
	std::uint32_t detailLevel;
	MaterialHandle material;
	TerrainShading shading = TerrainShading::layered;
};

}
