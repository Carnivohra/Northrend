#include "Presentation/Map/Object/effects.hpp"

#include <algorithm>
#include <bit>

namespace Northrend {

MapObjectEffects::MapObjectEffects(const M2Animation& clip) {
	rows.resize(clip.layers.size() * 5);
	const auto matrices = rows.size();

	if (clip.billboards) {
		bones.resize(std::min(clip.bones.size(), MeshSkin::MaximumBones));
		rows.resize(rows.size() + 4 * bones.size());
	}

	dynamicRows = rows.size();
	(void)sample(clip, 0);

	if (bones.empty()) {
		return;
	}

	skinOffset = static_cast<std::uint32_t>(rows.size()) + 1;
	const auto info = skinOffset;
	const auto influences = info + 2 * bones.size();
	rows.push_back({float(matrices), float(info), float(influences), 0});
	rows.resize(influences);

	for (const auto& influence : clip.influences) {
		M2Animation::Row entry;
		for (unsigned j = 0; j < 4; ++j) {
			entry[j] = float(influence.bones[j] * 256U + influence.weights[j]);
		}
		rows.push_back(entry);
	}

	std::vector<unsigned> path;
	for (unsigned i = 0; i < bones.size(); ++i) {
		const auto& bone = clip.bones[i];
		const auto p = bone.pivot;
		path.clear();
		for (int index = static_cast<int>(i); index >= 0; index = clip.bones[index].parent) {
			path.push_back(index);
			if (!clip.bones[index].viewDependent) {
				break;
			}
		}

		const auto start = rows.size();
		rows[info + 2 * i] = {p.x, p.y, p.z, float(bone.billboard)};
		rows[info + 2 * i + 1] = {float(start), float(path.size()), 0, 0};
		rows.resize(start + (path.size() + 3) / 4);

		for (std::size_t j = 0; j < path.size(); ++j) {
			rows[start + j / 4][j % 4] = float(path[path.size() - 1 - j]);
		}
	}
}

std::span<const std::byte> MapObjectEffects::sample(const M2Animation& clip, std::uint64_t time) {
	for (std::size_t i = 0; i < clip.layers.size(); ++i) {
		clip.sample_layer(clip.layers[i], time, std::span(rows).subspan(i * 5).first<5>());
	}

	if (!bones.empty()) {
		clip.sample_bones(time, bones, true);
		auto out = rows.begin() + clip.layers.size() * 5;
		for (const auto& matrix : bones) {
			out = std::ranges::copy(std::bit_cast<std::array<M2Animation::Row, 4>>(matrix), out).out;
		}
	}

	return std::as_bytes(std::span(rows).first(dynamicRows));
}

}
