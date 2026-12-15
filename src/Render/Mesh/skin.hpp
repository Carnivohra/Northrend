#pragma once

#include "Render/Mesh/vertex.hpp"

#include <array>
#include <span>

namespace Northrend {

struct MeshInfluence final {
	std::array<std::uint8_t, 4> weights, bones;
};

struct MeshSkin final {
	static constexpr std::size_t MaximumBones = 256;

	std::span<const MeshVertex> vertices;
	std::span<const MeshInfluence> influences;
	std::span<const std::uint32_t> vertexInfluences;
	std::size_t boneCount;
};

}
