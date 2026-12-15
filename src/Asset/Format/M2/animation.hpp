#pragma once

#include "Math/matrix.hpp"
#include "Math/vector.hpp"
#include "Render/Mesh/skin.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace Northrend {

struct M2Animation final {
	struct Track {
		std::vector<std::uint32_t> times;
		std::vector<std::array<float, 4>> values;
		std::uint32_t duration = 0;
		bool linear = false;
	};

	struct Bone {
		int parent;
		Vector3 pivot;
		Track translation, rotation, scale;
		unsigned billboard = 0;
		bool viewDependent = false;
	};

	struct TextureTransform {
		Track translation, rotation, scale;
	};

	struct Color {
		Track rgb, alpha;
	};

	static constexpr std::uint16_t None = 0xffff;

	struct Layer {
		std::array<std::uint16_t, 2> transforms {None, None};
		std::uint16_t color = None, weight = None;
		bool operator==(const Layer&) const = default;
	};

	using Row = std::array<float, 4>;
	std::vector<TextureTransform> textureTransforms;
	std::vector<Color> colors;
	std::vector<Track> weights;
	std::vector<Layer> layers;
	bool billboards = false;

	[[nodiscard]] bool active() const noexcept {
		return !bones.empty() || !layers.empty();
	}
	void sample_layer(const Layer& layer, std::uint64_t time, std::span<Row, 5> rows) const;
	using Influence = MeshInfluence;

	std::vector<Bone> bones;
	std::vector<Influence> influences;
	std::vector<std::uint32_t> vertexInfluences;
	using PoseMatrices = std::vector<std::array<float, 16>>;

	void sample_bones(std::uint64_t time, std::span<Matrix4> transforms, bool local = false) const;
	[[nodiscard]] bool update_pose(std::span<const MeshVertex> source, std::span<MeshVertex> output, std::uint64_t time,
		PoseMatrices& previous) const;
	void pose(std::span<const MeshVertex> source, std::span<MeshVertex> output, std::uint64_t time) const;
};

}
