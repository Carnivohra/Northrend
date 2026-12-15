#pragma once

#include "Math/vector.hpp"

#include <algorithm>
#include <type_traits>

namespace Northrend {

struct RenderClusterBounds final {
	Vector3 minimum;
	Vector3 maximum;

	void expand(const Vector3& low, const Vector3& high) noexcept {
		this->minimum =
			{std::min(this->minimum.x, low.x), std::min(this->minimum.y, low.y), std::min(this->minimum.z, low.z)};
		this->maximum =
			{std::max(this->maximum.x, high.x), std::max(this->maximum.y, high.y), std::max(this->maximum.z, high.z)};
	}

	[[nodiscard]] float squared_distance(const Vector3& eye) const noexcept {
		const auto dx = eye.x - std::clamp(eye.x, minimum.x, maximum.x);
		const auto dy = eye.y - std::clamp(eye.y, minimum.y, maximum.y);
		const auto dz = eye.z - std::clamp(eye.z, minimum.z, maximum.z);
		return dx * dx + dy * dy + dz * dz;
	}

	[[nodiscard]] float nearest_depth(const Vector3& eye, const Vector3& forward) const noexcept {
		const auto& lo = this->minimum;
		const auto& hi = this->maximum;
		return forward.x * ((forward.x >= 0 ? lo.x : hi.x) - eye.x) +
			forward.y * ((forward.y >= 0 ? lo.y : hi.y) - eye.y) + forward.z * ((forward.z >= 0 ? lo.z : hi.z) - eye.z);
	}
};

static_assert(std::is_trivially_copyable_v<RenderClusterBounds>);
static_assert(std::is_standard_layout_v<RenderClusterBounds>);

}
