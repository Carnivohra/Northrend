#pragma once

#include "Math/matrix.hpp"
#include "Math/vector.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace Northrend {

class Frustum final {
public:
	using PlaneMask = std::uint8_t;
	static constexpr PlaneMask AllPlanes = (1U << 6) - 1;
	static constexpr PlaneMask Outside = 1U << 6;
	[[nodiscard]] PlaneMask intersecting_planes(const Vector3& minimum, const Vector3& maximum, float margin = Margin,
		PlaneMask planes = AllPlanes) const noexcept;
	[[nodiscard]] bool intersects(const Vector3& minimum, const Vector3& maximum, PlaneMask planes,
		float margin = Margin) const noexcept;

	explicit Frustum(const Matrix4& matrix) noexcept;

	[[nodiscard]] bool intersects(const Vector3& minimum, const Vector3& maximum) const noexcept;

private:
	static constexpr std::size_t PlaneCount = 6;
	static constexpr std::size_t PlaneSize = 4;
	static constexpr float Margin = 1.0F;

	std::array<std::array<float, PlaneSize>, PlaneCount> planes;
};

}
