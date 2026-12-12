#include "Asset/Format/M2/m2.hpp"

#include "Asset/bytes.hpp"

#include <cmath>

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

	vertices.reserve(points.size() / 48);

	for (std::size_t i = 0; i < points.size(); i += 48) {
		vertices.push_back(
			{vector3(points, i), vector3(points, i + 20), {component(points, i + 32), component(points, i + 36)}});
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

		const auto texture = 16U * u16(textureLookup, 2U * u16(units, i + 16));

		if (u32(textures, texture) != 0) {
			continue;
		}

		const auto length = u32(textures, texture + 8);
		const std::size_t offset = u32(textures, texture + 12);

		if (!length || offset > model.size() || length > model.size() - offset ||
			model[offset + length - 1] != std::byte {}) {
			throw std::runtime_error("Invalid M2 texture name");
		}

		std::string_view path(reinterpret_cast<const char*>(model.data() + offset), length - 1);

		if (!path.empty()) {
			batches.push_back({start, count, path, u16(materials, material), u16(materials, material + 2)});
		}
	}
}

}
