#include "World/Map/Object/impostor.hpp"

#include "Asset/Format/BLP/blp.hpp"
#include "Asset/Stream/request.hpp"
#include "World/Map/Object/asset.hpp"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <numbers>
#include <stdexcept>

namespace Northrend {

namespace {

constexpr int Samples = ObjectImpostor::Tile * 2;

glm::vec3 vector(Vector3 v) {
	return {v.x, v.y, v.z};
}

float linear(unsigned s) {
	const float c = s / 255.0F;
	return c <= 0.04045F ? c / 12.92F : std::pow((c + 0.055F) / 1.055F, 2.4F);
}

std::uint8_t byte(float x) {
	return static_cast<std::uint8_t>(std::clamp(x * 255.0F + 0.5F, 0.0F, 255.0F));
}

std::uint8_t srgb(float c) {
	return byte(c <= 0.0031308F ? c * 12.92F : 1.055F * std::pow(c, 1.0F / 2.4F) - 0.055F);
}

struct Source {
	unsigned width, height;
	std::vector<glm::vec4> texels;

	Source(const AssetRequest& request, bool cutout) {
		const Blp blp(request.data());
		const TextureData& data = blp.texture();
		const auto levels = cutout ? data.cutout_mip_count() : data.mip_count();
		unsigned level = 0;

		while (level + 1 < levels && std::max(data.mip_width(level), data.mip_height(level)) > 128) {
			++level;
		}

		width = data.mip_width(level);
		height = data.mip_height(level);
		static const auto table = [] {
			std::array<float, 256> t;

			for (unsigned i = 0; i < t.size(); ++i) {
				t[i] = linear(i);
			}

			return t;
		}();
		texels.reserve(width * height);

		for (unsigned y = 0; y < height; ++y) {
			for (unsigned x = 0; x < width; ++x) {
				const auto p = data.texel(level, x, y);
				texels.emplace_back(table[p[0]], table[p[1]], table[p[2]], p[3] / 255.0F);
			}
		}
	}

	glm::vec4 sample(glm::vec2 uv) const {
		const float x = (uv.x - std::floor(uv.x)) * width + width - 0.5F;
		const float y = (uv.y - std::floor(uv.y)) * height + height - 0.5F;
		const unsigned x0 = static_cast<unsigned>(x) % width, x1 = (x0 + 1) % width;
		const unsigned y0 = static_cast<unsigned>(y) % height, y1 = (y0 + 1) % height;
		return glm::mix(glm::mix(texels[y0 * width + x0], texels[y0 * width + x1], x - std::floor(x)),
			glm::mix(texels[y1 * width + x0], texels[y1 * width + x1], x - std::floor(x)), y - std::floor(y));
	}
};

struct Sample {
	glm::vec3 color {}, normal {};
	float z = -2.0F;
	bool unlit = false;
};

struct Vertex {
	glm::vec3 screen, normal;
	glm::vec2 uv;
};

float cross2(glm::vec2 a, glm::vec2 b) {
	return a.x * b.y - a.y * b.x;
}

void rasterize_triangle(std::array<Sample, Samples * Samples>& samples, const Vertex& a, const Vertex& b,
	const Vertex& c, const MapObjectMaterial& material, const Source& source) {
	const glm::vec2 p = a.screen, ab = glm::vec2(b.screen) - p, ac = glm::vec2(c.screen) - p;
	const float area = cross2(ab, ac);

	if (std::abs(area) < 0.00001F || (!(material.flags & 4U) && area < 0)) {
		return;
	}

	const glm::vec2 lo = glm::min(p, glm::min(glm::vec2(b.screen), glm::vec2(c.screen)));
	const glm::vec2 hi = glm::max(p, glm::max(glm::vec2(b.screen), glm::vec2(c.screen)));
	const int endX = std::min(Samples - 1, int(std::floor(hi.x - 0.5F)));
	const int endY = std::min(Samples - 1, int(std::floor(hi.y - 0.5F)));

	for (int y = std::max(0, int(std::ceil(lo.y - 0.5F))); y <= endY; ++y) {
		for (int x = std::max(0, int(std::ceil(lo.x - 0.5F))); x <= endX; ++x) {
			const auto d = glm::vec2(x + 0.5F, y + 0.5F) - p;
			const float v = cross2(d, ac) / area, w = cross2(ab, d) / area, u = 1 - v - w;
			auto& sample = samples[y * Samples + x];
			const float z = u * a.screen.z + v * b.screen.z + w * c.screen.z;

			if (u < 0 || v < 0 || w < 0 || z <= sample.z) {
				continue;
			}

			const auto texel = source.sample(u * a.uv + v * b.uv + w * c.uv);

			if (material.blendMode == 1 && texel.a < 0.5F) {
				continue;
			}

			sample = {texel, u * a.normal + v * b.normal + w * c.normal, z, (material.flags & 1U) != 0};
		}
	}
}

void resolve_view(ObjectImpostor& atlas, unsigned origin, const std::array<Sample, Samples * Samples>& samples) {
	for (unsigned y = 0; y < ObjectImpostor::Tile; ++y) {
		for (unsigned x = 0; x < ObjectImpostor::Tile; ++x) {
			glm::vec3 rgb {}, normal {};
			float z = 0;
			unsigned covered = 0, unlit = 0;

			for (unsigned dy : {0U, 1U}) {
				for (unsigned dx : {0U, 1U}) {
					const auto& s = samples[(2 * y + dy) * Samples + 2 * x + dx];

					if (s.z <= -2) {
						continue;
					}

					rgb += s.color;
					normal += s.normal;
					z += s.z;
					unlit += s.unlit;
					++covered;
				}
			}

			if (!covered) {
				continue;
			}

			rgb *= 0.25F;
			const float coverage = covered * 0.25F;
			const auto at = origin + y * ObjectImpostor::Width + x;
			atlas.color[at] = {srgb(rgb.b), srgb(rgb.g), srgb(rgb.r), byte(coverage)};
			const auto n = normal / std::max(0.0001F, glm::length(normal));
			// Octahedral normals leave a channel for independently lit material layers.
			glm::vec2 oct = glm::vec2(n) / std::max(0.0001F, std::abs(n.x) + std::abs(n.y) + std::abs(n.z));

			if (n.z < 0) {
				oct = {(1 - std::abs(oct.y)) * (oct.x < 0 ? -1 : 1), (1 - std::abs(oct.x)) * (oct.y < 0 ? -1 : 1)};
			}

			atlas.surface[at] =
				{byte((oct.x * 0.5F + 0.5F) * coverage), byte((oct.y * 0.5F + 0.5F) * coverage), byte(unlit * 0.25F),
					byte((z / covered * 0.5F + 0.5F) * coverage)};
		}
	}
}
}

bool ObjectImpostor::eligible(const MapObjectAsset& asset) {
	const auto materials = asset.materials();

	if (std::ranges::none_of(materials, [](const auto& m) { return m.blendMode == 1; })) {
		return false;
	}

	for (const auto& m : materials) {
		if (!m.texture1) {
			return false;
		}
	}

	std::size_t count = 0;

	for (const auto& section : asset.geometry().sections()) {
		count += section.indexCount;
	}

	return count >= 72 && count <= 24000 && !asset.geometry().clusters().empty();
}

ObjectImpostor::ObjectImpostor(const MapObjectAsset& asset, std::span<const AssetRequest> requests,
	std::stop_token stop) : color(Width * Height), surface(Width * Height) {
	const auto& geometry = asset.geometry();
	const auto& bounds = geometry.clusters().front();
	const auto middle = (vector(bounds.minimum) + vector(bounds.maximum)) * 0.5F;
	center = {middle.x, middle.y, middle.z};

	for (const auto& v : geometry.vertices()) {
		radius = std::max(radius, glm::length(vector(v.position) - middle));
	}

	if (radius <= 0.0F) {
		return;
	}

	// Leave room for the bilinear footprint around each view in the atlas.
	radius *= float(Tile) / (Tile - 2);
	std::vector<Source> sources;
	sources.reserve(requests.size());

	for (std::size_t i = 0; i < requests.size(); ++i) {
		sources.emplace_back(requests[i], asset.materials()[i].blendMode == 1);
	}

	std::vector<Vertex> vertices(geometry.vertices().size());

	for (unsigned iy = 0; iy < Pitch; ++iy) {
		const float pitch = (float(iy) / (Pitch - 1) - 0.5F) * std::numbers::pi_v<float>;

		for (unsigned ix = 0; ix < Yaw; ++ix) {
			if (stop.stop_requested()) {
				throw std::runtime_error("M2 impostor cancelled");
			}

			const float yaw = ix * (2 * std::numbers::pi_v<float> / Yaw);
			const glm::vec3 dir {std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), std::sin(pitch)};
			const glm::vec3 right {-std::sin(yaw), std::cos(yaw), 0}, up = glm::cross(dir, right);

			for (std::size_t i = 0; i < vertices.size(); ++i) {
				const auto& v = geometry.vertices()[i];
				const auto p = (vector(v.position) - middle) / radius;
				vertices[i] = Vertex {
					.screen =
						{(glm::dot(p, right) + 1) * 0.5F * Samples, (glm::dot(p, up) + 1) * 0.5F * Samples,
							glm::dot(p, dir)},
					.normal = {v.normal[0] / 127.0F, v.normal[1] / 127.0F, v.normal[2] / 127.0F},
					.uv = {v.textureCoordinates[0], v.textureCoordinates[1]}
				};
			}

			std::array<Sample, Samples * Samples> samples {};

			for (const auto& section : geometry.sections()) {
				const auto indices = geometry.section_indices(section, 0);

				for (std::size_t i = 0; i < indices.size(); i += 3) {
					auto id = section.material;

					if (id >= sources.size()) {
						const auto& palette = geometry.texture_palettes()[id - sources.size()];
						id = palette[geometry.vertices()[indices[i]].textures[0]];
					}

					if (asset.materials()[id].blendMode > 1) {
						continue;
					}

					rasterize_triangle(samples, vertices[indices[i]], vertices[indices[i + 1]],
						vertices[indices[i + 2]], asset.materials()[id], sources[id]);
				}
			}

			if (std::ranges::none_of(samples, [](const Sample& sample) { return sample.z > -2.0F; })) {
				// Keep the native model if the atlas resolution loses an entire view.
				radius = 0;
				return;
			}

			resolve_view(*this, iy * Tile * Width + ix * Tile, samples);
		}
	}
}
}
