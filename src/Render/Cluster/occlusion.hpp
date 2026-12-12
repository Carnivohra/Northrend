#pragma once

#include "Render/camera.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace Northrend {

// Full entity IDs include the generation, so a streamed replacement never inherits a hidden result.
class ClusterOcclusion final {
public:
	static bool compatible(const Camera& a, const Camera& b) noexcept {
		const auto dx = a.position.x - b.position.x, dy = a.position.y - b.position.y, dz = a.position.z - b.position.z;
		const auto dot = a.orientation.x * b.orientation.x + a.orientation.y * b.orientation.y +
			a.orientation.z * b.orientation.z + a.orientation.w * b.orientation.w;
		return dx * dx + dy * dy + dz * dz <= 4.0F && std::abs(dot) >= 0.99999F &&
			a.verticalFieldOfView == b.verticalFieldOfView && a.nearPlane == b.nearPlane && a.farPlane == b.farPlane;
	}

	void validate(const Camera& view, int width, int height) noexcept {
		if (width != viewportWidth || height != viewportHeight || !compatible(camera, view)) {
			clear();
		}

		viewportWidth = width;
		viewportHeight = height;
	}

	void publish(std::vector<std::uint64_t>& ids, const Camera& view) {
		std::ranges::sort(ids);

		if (hidden != ids) {
			hidden.swap(ids);
			++revision;
		}

		camera = view;
	}

	void clear() noexcept {
		if (!hidden.empty()) {
			hidden.clear();
			++revision;
		}
	}

	[[nodiscard]] bool contains(std::uint64_t id) const noexcept {
		return std::ranges::binary_search(hidden, id);
	}

	[[nodiscard]] bool empty() const noexcept {
		return hidden.empty();
	}

	[[nodiscard]] std::uint64_t version() const noexcept {
		return revision;
	}

private:
	Camera camera;
	int viewportWidth = 0, viewportHeight = 0;
	std::uint64_t revision = 0;
	std::vector<std::uint64_t> hidden;
};
}
