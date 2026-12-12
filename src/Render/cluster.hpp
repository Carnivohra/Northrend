#pragma once

#include "Math/vector.hpp"

#include <cstdint>
#include <type_traits>

namespace Northrend {

struct RenderCluster final {
	Vector3 minimum;
	Vector3 maximum;
	std::uint32_t firstSection;
	std::uint32_t sectionCount;
	float distantError = 0.0F;
};

static_assert(std::is_trivially_copyable_v<RenderCluster>);
static_assert(std::is_standard_layout_v<RenderCluster>);

}
