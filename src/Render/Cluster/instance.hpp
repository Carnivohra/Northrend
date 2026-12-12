#pragma once

#include "Math/vector.hpp"

#include <cstdint>
#include <type_traits>

namespace Northrend {

struct RenderClusterInstance final {
	Vector3 minimum;
	Vector3 maximum;
	std::uint64_t entity;
	std::uint32_t firstReference;
	std::uint32_t referenceCount;
};

static_assert(std::is_trivially_copyable_v<RenderClusterInstance>);
static_assert(std::is_standard_layout_v<RenderClusterInstance>);

}
