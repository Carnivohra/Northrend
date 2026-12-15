#include "Asset/Format/M2/animation.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <stdexcept>

namespace Northrend {
namespace {

glm::vec4 sample(const M2Animation::Track& track, std::uint64_t elapsed, glm::vec4 fallback, bool rotation = false) {
	if (track.times.empty()) {
		return fallback;
	}

	const auto time = track.duration ? elapsed % track.duration : 0;
	const auto next = std::upper_bound(track.times.begin(), track.times.end(), time);
	const std::size_t second = next - track.times.begin();
	const auto value = [&](std::size_t index) {
		const auto& v = track.values[index];
		return glm::vec4(v[0], v[1], v[2], v[3]);
	};

	if (second == 0 || second == track.times.size() || !track.linear) {
		return value(second ? second - 1 : 0);
	}

	const auto first = second - 1;
	const float alpha = float(time - track.times[first]) / float(track.times[second] - track.times[first]);
	auto a = value(first);
	auto b = value(second);

	if (rotation && glm::dot(a, b) < 0) {
		b = -b;
	}

	return glm::mix(a, b, alpha);
}

}

void M2Animation::sample_bones(std::uint64_t time, std::span<Matrix4> transforms, bool local) const {
	if (transforms.size() > bones.size()) {
		throw std::invalid_argument("M2 pose exceeds the skeleton");
	}

	for (std::size_t i = 0; i < transforms.size(); ++i) {
		const auto& bone = bones[i];
		const glm::vec3 pivot(bone.pivot.x, bone.pivot.y, bone.pivot.z);
		const glm::vec3 translation(sample(bone.translation, time, glm::vec4(0)));
		const auto rotation = sample(bone.rotation, time, {0, 0, 0, 1}, true);
		const auto orientation = glm::dot(rotation, rotation) > 0 ? glm::normalize(rotation) : glm::vec4(0, 0, 0, 1);
		const glm::vec3 scale(sample(bone.scale, time, glm::vec4(1)));
		const auto parent = (local && bone.viewDependent) || bone.parent < 0 ?
			glm::mat4(1) :
			std::bit_cast<glm::mat4>(transforms[bone.parent]);
		const auto rotated = glm::translate(parent, pivot + translation) *
			glm::mat4_cast(glm::quat(orientation.w, orientation.x, orientation.y, orientation.z));
		transforms[i] = std::bit_cast<Matrix4>(glm::translate(glm::scale(rotated, scale), -pivot));
	}
}

void M2Animation::sample_layer(const Layer& layer, std::uint64_t time, std::span<Row, 5> rows) const {
	for (unsigned stage = 0; stage < 2; ++stage) {
		glm::mat3 basis(1);
		glm::vec3 offset(0);

		if (layer.transforms[stage] != None) {
			const auto& uv = textureTransforms[layer.transforms[stage]];
			const auto q = sample(uv.rotation, time, {0, 0, 0, 1}, true);
			if (glm::dot(q, q) > 0) {
				basis = glm::mat3_cast(glm::normalize(glm::quat(q.w, q.x, q.y, q.z)));
			}
			const glm::vec3 scale(sample(uv.scale, time, glm::vec4(1)));
			for (int axis = 0; axis < 3; ++axis) {
				basis[axis] *= scale[axis];
			}
			const glm::vec3 center(0.5F, 0.5F, 0);
			offset = glm::vec3(sample(uv.translation, time, glm::vec4(0))) + center - basis * center;
		}

		rows[stage * 2] = {basis[0].x, basis[1].x, offset.x, 0};
		rows[stage * 2 + 1] = {basis[0].y, basis[1].y, offset.y, 0};
	}

	glm::vec4 color(1);

	if (layer.color != None) {
		const auto& track = colors[layer.color];
		color = sample(track.rgb, time, glm::vec4(1));
		color.a = sample(track.alpha, time, glm::vec4(1)).x;
	}

	if (layer.weight != None) {
		color.a *= sample(weights[layer.weight], time, glm::vec4(1)).x;
	}

	rows[4] = {color.r, color.g, color.b, color.a};
}

void M2Animation::pose(std::span<const MeshVertex> source, std::span<MeshVertex> output, std::uint64_t time) const {
	PoseMatrices previous;
	(void)update_pose(source, output, time, previous);
}

bool M2Animation::update_pose(std::span<const MeshVertex> source, std::span<MeshVertex> output, std::uint64_t time,
	PoseMatrices& previous) const {
	const bool indexed = !vertexInfluences.empty();

	if (source.size() != (indexed ? vertexInfluences.size() : influences.size()) || output.size() != source.size()) {
		throw std::invalid_argument("M2 pose vertex count does not match the skin");
	}

	std::vector<Matrix4> transforms(bones.size());

	sample_bones(time, transforms);

	struct SkinTransform {
		glm::mat4 blend {0};
		glm::mat3 normal {0};
		float weight = 0;
		bool changed = false;
	};

	std::vector<SkinTransform> palette(influences.size());
	const bool first = previous.size() != palette.size();
	previous.resize(palette.size());
	bool changed = false;

	for (std::size_t i = 0; i < influences.size(); ++i) {
		const auto& influence = influences[i];
		auto& transform = palette[i];
		unsigned total = 0;

		for (unsigned j = 0; j < 4; ++j) {
			if (influence.weights[j]) {
				transform.blend += std::bit_cast<glm::mat4>(transforms[influence.bones[j]]) *
					float(influence.weights[j]);
				total += influence.weights[j];
			}
		}

		const auto matrix = std::bit_cast<std::array<float, 16>>(transform.blend);
		transform.changed = first || previous[i] != matrix;

		if (!transform.changed) {
			continue;
		}

		changed = true;
		previous[i] = matrix;
		transform.weight = float(total);

		if (!total) {
			continue;
		}

		const glm::mat3 basis(transform.blend / transform.weight);

		if (std::abs(glm::determinant(basis)) > 1e-8F) {
			transform.normal = glm::transpose(glm::inverse(basis));
		}
	}

	if (!changed) {
		return false;
	}

	for (std::size_t i = 0; i < source.size(); ++i) {
		const auto& vertex = source[i];
		const auto& transform = palette[indexed ? vertexInfluences[i] : i];
		if (!transform.changed) {
			continue;
		}

		output[i] = vertex;

		if (!transform.weight) {
			continue;
		}

		const auto& p = vertex.position;
		const auto position = transform.blend * glm::vec4(p.x, p.y, p.z, 1) / transform.weight;
		output[i].position = {position.x, position.y, position.z};
		auto normal = transform.normal * glm::vec3(vertex.normal[0], vertex.normal[1], vertex.normal[2]);
		if (glm::dot(normal, normal) > 0) {
			normal = glm::normalize(normal) * 127.0F;
			for (int axis = 0; axis < 3; ++axis) {
				output[i].normal[axis] = static_cast<std::int8_t>(std::round(normal[axis]));
			}
		}
	}

	return true;
}

}
