#pragma once

#include "Asset/Format/M2/animation.hpp"
#include "Render/Cluster/bounds.hpp"

#include <optional>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace Northrend {

struct M2 final {
	struct Vertex final {
		Vector3 position;
		Vector3 normal;
		std::array<float, 2> uv, uv2;
	};

	struct Batch final {
		std::uint32_t firstIndex;
		std::uint32_t indexCount;
		std::string_view texture;
		std::uint16_t flags;
		std::uint16_t blend;
		std::string_view texture2;
		std::uint32_t shader = 0, wrap = 0, layer = 0;
	};

	M2(std::span<const std::byte> model, std::span<const std::byte> skin);
	M2Animation animation;
	std::optional<RenderClusterBounds> animationBounds;
	std::vector<Vertex> vertices;
	std::vector<std::uint16_t> indices;
	std::vector<Batch> batches;

private:
	void parse_version264(std::span<const std::byte> model, std::span<const std::byte> skin);
};

}
