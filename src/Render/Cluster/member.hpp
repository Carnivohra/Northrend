#pragma once

#include "ECS/entity.hpp"

#include <type_traits>

namespace Northrend {

struct RenderClusterMember final {
	Entity cluster;
};

static_assert(std::is_trivially_copyable_v<RenderClusterMember>);
static_assert(std::is_standard_layout_v<RenderClusterMember>);

}
