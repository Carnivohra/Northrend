#pragma once

#include "Math/vector.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace Northrend {

// Texture names borrow the model bytes for the duration of mesh preparation.
struct M2 final {
	struct Vertex final {
		Vector3 position;
		Vector3 normal;
		std::array<float, 2> uv;
	};

	struct Batch final {
		std::uint32_t firstIndex;
		std::uint32_t indexCount;
		std::string_view texture;
		std::uint16_t flags;
		std::uint16_t blend;
	};

	M2(std::span<const std::byte> model, std::span<const std::byte> skin);
	std::vector<Vertex> vertices;
	std::vector<std::uint16_t> indices;
	std::vector<Batch> batches;

private:
	void parse_version264(std::span<const std::byte> model, std::span<const std::byte> skin);
};
}
