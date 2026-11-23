#pragma once

#include "Math/vector.hpp"

#include <type_traits>

namespace Northrend {

struct RenderClusterBounds final {
	Vector3 minimum;
	Vector3 maximum;
};

static_assert(std::is_trivially_copyable_v<RenderClusterBounds>);
static_assert(std::is_standard_layout_v<RenderClusterBounds>);

}
