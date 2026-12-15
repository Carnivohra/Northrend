#include "Asset/Format/M2/m2.hpp"

#include "Asset/bytes.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace Northrend {
namespace {
using Bytes = std::span<const std::byte>;

std::uint32_t u32(Bytes bytes, std::size_t offset) {
	return read_little_endian<std::uint32_t>(bytes, offset, "M2 field exceeds asset");
}

std::uint16_t u16(Bytes bytes, std::size_t offset) {
	return read_little_endian<std::uint16_t>(bytes, offset, "M2 field exceeds asset");
}

Bytes array(Bytes bytes, std::size_t header, std::size_t stride) {
	const auto count = u32(bytes, header);
	const auto offset = u32(bytes, header + 4);

	if (offset > bytes.size() || count > (bytes.size() - offset) / stride) {
		throw std::runtime_error("M2 array exceeds asset");
	}

	return bytes.subspan(offset, count * stride);
}

float component(Bytes bytes, std::size_t offset) {
	const float value = std::bit_cast<float>(u32(bytes, offset));

	if (!std::isfinite(value)) {
		throw std::runtime_error("Non-finite M2 vertex");
	}

	return value;
}

Vector3 vector3(Bytes bytes, std::size_t i) {
	return {component(bytes, i), component(bytes, i + 4), component(bytes, i + 8)};
}

enum class Key { vector, packedRotation, rotation, opacity };

M2Animation read_animation(Bytes model, Bytes points) {
	const auto sequences = array(model, 28, 64);
	const auto loops = array(model, 20, 4);
	const auto bones = array(model, 44, 88);
	std::size_t selected = sequences.size();

	for (std::size_t i = 0; i < sequences.size(); i += 64) {
		if ((u32(sequences, i + 12) & 0x60) != 0x20) {
			continue;
		}

		if (selected == sequences.size() || u16(sequences, i) == 0) {
			selected = i;
		}

		if (u16(sequences, i) == 0) {
			break;
		}
	}

	const auto track = [&](std::size_t header, Key type) {
		M2Animation::Track result;
		const auto global = u16(model, header + 2);
		const auto mode = u16(model, header);

		if (mode > 1 || (global == 0xffff && selected == sequences.size())) {
			return result;
		}

		const auto index = global == 0xffff ? selected / 64 : 0;
		const auto times = array(model, header + 4, 8);
		const auto keys = array(model, header + 12, 8);

		if (index >= times.size() / 8 || index >= keys.size() / 8) {
			return result;
		}

		const auto stamps = array(model, times.data() - model.data() + 8 * index, 4);
		const auto stride = type == Key::packedRotation ? 8U :
			type == Key::rotation						? 16U :
			type == Key::opacity						? 2U :
														  12U;
		const auto values = array(model, keys.data() - model.data() + 8 * index, stride);

		if (stamps.size() / 4 != values.size() / stride) {
			throw std::runtime_error("Mismatched M2 animation keys");
		}

		result.duration = global == 0xffff ? u32(sequences, selected + 4) : u32(loops, 4U * global);
		result.linear = mode == 1;

		for (std::size_t k = 0; k < stamps.size() / 4; ++k) {
			result.times.push_back(u32(stamps, k * 4));
			std::array<float, 4> v {};
			if (type == Key::packedRotation) {
				for (unsigned j = 0; j < 4; ++j) {
					const int n = std::bit_cast<std::int16_t>(u16(values, k * stride + j * 2));
					v[j] = (n < 0 ? n + 32768 : n - 32767) / 32767.0F;
				}
			} else if (type == Key::opacity) {
				v[0] = std::clamp(std::bit_cast<std::int16_t>(u16(values, k * stride)) / 32767.0F, 0.0F, 1.0F);
			} else {
				const auto xyz = vector3(values, k * stride);
				v = {xyz.x, xyz.y, xyz.z, type == Key::rotation ? component(values, k * stride + 12) : 0};
			}
			result.values.push_back(v);
		}

		if (!std::ranges::is_sorted(result.times)) {
			throw std::runtime_error("Unordered M2 animation timestamps");
		}

		return result;
	};

	M2Animation result;
	const auto readTracks = [&](std::size_t header, unsigned stride, auto append) {
		const auto data = array(model, header, stride);
		for (std::size_t i = 0; i < data.size(); i += stride) {
			append(data.data() - model.data() + i);
		}
	};

	readTracks(96, 60, [&](auto i) {
		result.textureTransforms.push_back(
			{track(i, Key::vector), track(i + 20, Key::rotation), track(i + 40, Key::vector)});
	});
	readTracks(72, 40, [&](auto i) { result.colors.push_back({track(i, Key::vector), track(i + 20, Key::opacity)}); });
	readTracks(88, 20, [&](auto i) { result.weights.push_back(track(i, Key::opacity)); });

	bool animated = false;
	for (std::size_t i = 0; i < bones.size(); i += 88) {
		const int parent = std::bit_cast<std::int16_t>(u16(bones, i + 8));
		if (parent < -1 || parent >= static_cast<int>(i / 88)) {
			throw std::runtime_error("Invalid M2 bone hierarchy");
		}

		const auto offset = bones.data() - model.data() + i;
		auto& bone = result.bones.emplace_back(M2Animation::Bone {
			parent, vector3(bones, i + 76), track(offset + 16, Key::vector), track(offset + 36, Key::packedRotation),
			track(offset + 56, Key::vector), u32(bones, i + 4) & 0x78U
		});
		bone.viewDependent = bone.billboard || (parent >= 0 && result.bones[parent].viewDependent);
		result.billboards |= bone.billboard != 0;
		animated |= bone.translation.times.size() > 1 || bone.rotation.times.size() > 1 || bone.scale.times.size() > 1;
	}

	if (!animated && !result.billboards) {
		result.bones.clear();
		return result;
	}

	std::unordered_map<std::uint64_t, std::uint32_t> palette;
	result.vertexInfluences.reserve(points.size() / 48);

	for (std::size_t i = 0; i < points.size(); i += 48) {
		M2Animation::Influence influence {};
		for (unsigned j = 0; j < 4; ++j) {
			influence.weights[j] = std::to_integer<std::uint8_t>(points[i + 12 + j]);
			influence.bones[j] = std::to_integer<std::uint8_t>(points[i + 16 + j]);
			if (influence.weights[j] && influence.bones[j] >= result.bones.size()) {
				throw std::runtime_error("M2 vertex references missing animation bone");
			}
		}
		const auto [position, inserted] = palette.try_emplace(std::bit_cast<std::uint64_t>(influence),
			result.influences.size());

		if (inserted) {
			result.influences.push_back(influence);
		}

		result.vertexInfluences.push_back(position->second);
	}

	return result;
}

}

void M2::parse_version264(const Bytes model, const Bytes skin) {
	if (u32(skin, 0) != 0x4E494B53 || !u32(model, 68)) {
		throw std::runtime_error("Missing M2 skin profile");
	}

	const auto points = array(model, 60, 48);
	const auto textures = array(model, 80, 16);
	const auto materials = array(model, 112, 4);
	const auto textureLookup = array(model, 128, 2);
	const auto vertexLookup = array(skin, 4, 2);
	const auto triangles = array(skin, 12, 2);
	const auto sections = array(skin, 28, 48);
	const auto units = array(skin, 36, 24);

	animation = read_animation(model, points);

	if (!animation.bones.empty()) {
		animationBounds = RenderClusterBounds {vector3(model, 160), vector3(model, 172)};
	}

	vertices.reserve(points.size() / 48);

	for (std::size_t i = 0; i < points.size(); i += 48) {
		vertices.push_back(
			{vector3(points, i), vector3(points, i + 20), {component(points, i + 32), component(points, i + 36)},
				{component(points, i + 40), component(points, i + 44)}});
	}

	indices.reserve(triangles.size() / 2);

	for (std::size_t i = 0; i < triangles.size(); i += 2) {
		const auto vertex = u16(vertexLookup, 2U * u16(triangles, i));

		if (vertex >= vertices.size()) {
			throw std::runtime_error("M2 triangle references missing vertex");
		}

		indices.push_back(vertex);
	}

	for (std::size_t i = 0; i < units.size(); i += 24) {
		const auto section = 48U * u16(units, i + 4);
		const auto material = 4U * u16(units, i + 10);
		const auto start = (std::uint32_t(u16(sections, section + 2)) << 16) | u16(sections, section + 8);
		const auto count = u16(sections, section + 10);

		if (start > indices.size() || count > indices.size() - start || count % 3) {
			throw std::runtime_error("Invalid M2 section index range");
		}

		if (!count || !u16(units, i + 14)) {
			continue;
		}

		const auto coords = array(model, 136, 2);
		const auto weights = array(model, 144, 2);
		const auto transforms = array(model, 152, 2);
		const auto combo = [](Bytes table, unsigned index) {
			return index < table.size() / 2 ? u16(table, index * 2) : M2Animation::None;
		};
		const auto flags = u16(materials, material);
		const auto blend = u16(materials, material + 2);
		const auto stages = std::min<unsigned>(2, u16(units, i + 14));
		M2Animation::Layer layer;
		layer.color = u16(units, i + 8);
		layer.weight = combo(weights, u16(units, i + 20));
		Batch batch {start, count, {}, flags, blend, {}};
		const auto combiners = (u32(model, 16) & 8U) ? array(model, 304, 2) : Bytes {};
		const auto shader = u16(units, i + 2);

		for (unsigned stage = 0; stage < stages; ++stage) {
			const auto texture = 16U * u16(textureLookup, 2U * (u16(units, i + 16) + stage));

			if (u32(textures, texture) != 0) {
				continue;
			}

			const auto length = u32(textures, texture + 8);
			const std::size_t offset = u32(textures, texture + 12);

			if (!length || offset > model.size() || length > model.size() - offset ||
				model[offset + length - 1] != std::byte {}) {
				throw std::runtime_error("Invalid M2 texture name");
			}

			(stage ?
					batch.texture2 :
					batch.texture) = std::string_view(reinterpret_cast<const char*>(model.data() + offset), length - 1);
			batch.wrap |= (u32(textures, texture + 4) & 3U) << (stage * 2);
			const auto coord = combo(coords, u16(units, i + 18) + stage);
			const unsigned uv = coord > 2 && !coords.empty() ? 2 : coord == 1;
			const auto op = combo(combiners, shader + stage);
			const unsigned combine = op <= 7 && (stage || blend) ? op : stage || blend ? 1 : 0;
			batch.shader |= ((uv << 3) | combine) << (stage * 5);
			layer.transforms[stage] = combo(transforms, u16(units, i + 22) + stage);
		}

		if (batch.texture.empty()) {
			continue;
		}

		if (layer.color >= animation.colors.size()) {
			layer.color = M2Animation::None;
		}

		if (layer.weight >= animation.weights.size() ||
			std::ranges::all_of(animation.weights[layer.weight].values,
				[](const auto& value) { return value[0] == 1.0F; })) {
			layer.weight = M2Animation::None;
		}

		for (auto& index : layer.transforms) {
			if (index >= animation.textureTransforms.size()) {
				index = M2Animation::None;
			}
		}

		if (layer != M2Animation::Layer {}) {
			const auto existing = std::ranges::find(animation.layers, layer);
			batch.layer = static_cast<std::uint32_t>(existing - animation.layers.begin()) + 1;
			if (existing == animation.layers.end()) {
				animation.layers.push_back(layer);
			}
		}

		batches.push_back(batch);
	}
}

}
