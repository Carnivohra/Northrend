#include "World/Map/Object/geometry.hpp"

#include "Render/Cluster/bounds.hpp"

#include "Asset/Format/M2/m2.hpp"
#include "Render/Material/data.hpp"
#include "Asset/Format/WMO/group.hpp"
#include "Asset/Format/WMO/wmo.hpp"

#include <glm/packing.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <meshoptimizer.h>
#include <stdexcept>
#include <tuple>

namespace Northrend {

std::int8_t MapObjectGeometry::encode_normal(const float value) noexcept {
	const float normalized = std::clamp(value, -1.0F, 1.0F);
	return static_cast<std::int8_t>(std::lround(normalized * 127.0F));
}

MapObjectGeometry::MapObjectGeometry(const Wmo& root, const std::span<const WmoGroup> groups,
	const std::stop_token stopToken) {
	if (groups.size() != root.header().groupCount) {
		throw std::invalid_argument("Map object group count does not match its root");
	}

	std::size_t vertexCount = 0;
	std::size_t indexCount = 0;
	std::size_t sectionCount = 0;

	for (const WmoGroup& group : groups) {
		vertexCount += group.vertices().size();

		for (const auto& batch : group.batches()) {
			indexCount += batch.indexCount;
		}

		sectionCount += group.batches().size();
	}

	if (vertexCount > std::numeric_limits<std::uint32_t>::max() ||
		indexCount > std::numeric_limits<std::uint32_t>::max() ||
		sectionCount > std::numeric_limits<std::uint32_t>::max()) {
		throw std::overflow_error("WMO geometry exceeds the presentation index range");
	}

	this->meshVertices.reserve(vertexCount);
	this->meshIndices.reserve(indexCount);
	this->meshSections.reserve(sectionCount);
	this->renderClusters.reserve(groups.size());
	std::uint32_t vertexBase = 0;

	for (const WmoGroup& group : groups) {
		if (stopToken.stop_requested()) {
			throw std::runtime_error("WMO geometry preparation cancelled");
		}

		const std::span<const Vector3> positions = group.vertices();
		const std::span<const Vector3> normals = group.normals();
		const std::span<const WmoGroup::TextureCoordinate> coordinates = group.texture_coordinates(0);
		const std::uint32_t vertexOffset = static_cast<std::uint32_t>(this->meshVertices.size());
		constexpr std::uint32_t indexWindow = 1U << 16;

		if (positions.size() + static_cast<std::uint64_t>(vertexOffset - vertexBase) > indexWindow) {
			vertexBase = vertexOffset;
		}

		const auto groupOffset = vertexOffset - vertexBase;
		const std::uint32_t firstSection = static_cast<std::uint32_t>(this->meshSections.size());

		for (std::size_t vertex = 0; vertex < positions.size(); ++vertex) {
			const Vector3& normal = normals[vertex];
			this->meshVertices.push_back(MeshVertex {
				.position = positions[vertex],
				.normal = {encode_normal(normal.x), encode_normal(normal.y), encode_normal(normal.z), 0},
				.textureCoordinates = {coordinates[vertex].u, coordinates[vertex].v}
			});
		}

		const auto key = [&root](const WmoGroup::Batch& batch) {
			const bool opaque = batch.material < root.header().materialCount &&
				root.material(batch.material).blendMode < 2;
			return opaque ? std::tuple {false, batch.material, batch.flags} :
							std::tuple {true, std::uint8_t {0}, std::uint8_t {0}};
		};
		std::vector<WmoGroup::Batch> batches(group.batches().begin(), group.batches().end());
		std::stable_sort(batches.begin(), batches.end(),
			[&](const auto& left, const auto& right) { return key(left) < key(right); });
		const WmoGroup::Batch* previous = nullptr;

		for (const auto& batch : batches) {
			const auto batchKey = key(batch);

			if (previous && !std::get<0>(batchKey) && batchKey == key(*previous) &&
				this->meshSections.back().indexCount % 3 == 0) {
				this->meshSections.back().indexCount += batch.indexCount;
			} else {
				this->meshSections.push_back(MapObjectSection {
					.firstIndex = static_cast<std::uint32_t>(this->meshIndices.size()),
					.indexCount = batch.indexCount,
					.firstVertex = vertexBase,
					.material = batch.material,
					.meshSection = 0
				});
			}

			const auto indices = group.indices().subspan(batch.firstIndex, batch.indexCount);

			if (groupOffset == 0) {
				this->meshIndices.insert(this->meshIndices.end(), indices.begin(), indices.end());
			} else {
				for (auto index : indices) {
					this->meshIndices.push_back(static_cast<std::uint16_t>(groupOffset + index));
				}
			}

			previous = &batch;
		}

		this->renderClusters.push_back(RenderCluster {
			.minimum = group.header().minimum,
			.maximum = group.header().maximum,
			.firstSection = firstSection,
			.sectionCount = static_cast<std::uint32_t>(this->meshSections.size()) - firstSection
		});
	}

	this->prepare_sections(root, groups, stopToken);

	std::vector<std::uint32_t> uploadOrder(this->meshSections.size());
	std::iota(uploadOrder.begin(), uploadOrder.end(), 0U);
	std::stable_sort(uploadOrder.begin(), uploadOrder.end(), [this](auto a, auto b) {
		const auto& left = this->meshSections[a];
		const auto& right = this->meshSections[b];
		return std::tie(left.firstVertex, left.material) < std::tie(right.firstVertex, right.material);
	});

	for (std::size_t i = 0; i < uploadOrder.size(); ++i) {
		this->meshSections[uploadOrder[i]].meshSection = static_cast<std::uint32_t>(i);
	}
}

namespace {

std::size_t collect_palette(const auto& compatible, const std::span<const MapObjectSection> sections,
	const std::span<const std::uint16_t> indices, std::span<std::int8_t> slots, std::vector<std::uint32_t>& palette) {
	palette.clear();
	std::size_t count = 0;

	for (const auto& section : sections) {
		if (section.indexCount % 3 != 0 || !section.indexCount || section.firstVertex != sections.front().firstVertex ||
			!compatible(sections.front().material, section.material)) {
			break;
		}

		const bool newSlot = palette.empty() || palette.back() != section.material;

		if (newSlot && palette.size() == MaterialData::MaximumTextures) {
			break;
		}

		const auto slot = static_cast<std::int8_t>(newSlot ? palette.size() : palette.size() - 1);
		const auto vertices = indices.subspan(section.firstIndex, section.indexCount);
		const auto window = slots.subspan(section.firstVertex);

		if (std::ranges::any_of(vertices, [&](auto vertex) { return window[vertex] >= 0 && window[vertex] != slot; })) {
			break;
		}

		if (newSlot) {
			palette.push_back(section.material);
		}

		for (auto vertex : vertices) {
			window[vertex] = slot;
		}

		++count;
	}

	return std::max<std::size_t>(1, count);
}

std::span<const std::uint16_t> simplify_wmo_section(const std::span<const MeshVertex> window,
	const std::span<const std::uint16_t> indices, const float extent, std::vector<std::uint16_t>& reduced,
	float& error) {
	constexpr std::array<float, 2> uvWeights {0.2F, 0.2F};
	const auto& vertex = window.front();
	reduced.resize(indices.size());
	float sectionError = 0.0F;
	const auto size = meshopt_simplifyWithAttributes(reduced.data(), indices.data(), indices.size(), &vertex.position.x,
		window.size(), sizeof(vertex), vertex.textureCoordinates.data(), sizeof(vertex), uvWeights.data(),
		uvWeights.size(), nullptr, std::max<std::size_t>(6, (indices.size() / 48) * 3), std::min(extent * 0.025F, 1.0F),
		meshopt_SimplifySparse | meshopt_SimplifyLockBorder | meshopt_SimplifyPermissive |
			meshopt_SimplifyErrorAbsolute,
		&sectionError);

	if (!size || size > indices.size() * 0.8) {
		return indices;
	}

	error = std::max({error, sectionError, std::min(extent / 128.0F, 0.25F)});
	return std::span(reduced).first(size);
}

}

void MapObjectGeometry::prepare_sections(const Wmo& root, const std::span<const WmoGroup> groups,
	const std::stop_token stopToken) {
	const auto source = std::move(this->meshSections);
	this->meshSections.reserve(source.size());
	std::vector<std::int8_t> slots(this->meshVertices.size(), -1);
	std::vector<std::uint32_t> palette;
	std::vector<std::uint16_t> reduced, distant;

	for (std::size_t i = 0; i < groups.size(); ++i) {
		auto& cluster = this->renderClusters[i];
		auto remaining = std::span(source).subspan(cluster.firstSection, cluster.sectionCount);
		cluster.firstSection = static_cast<std::uint32_t>(this->meshSections.size());
		const auto& lo = cluster.minimum;
		const auto& hi = cluster.maximum;
		const float extent = std::max({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z});

		while (!remaining.empty()) {
			if (stopToken.stop_requested()) {
				throw std::runtime_error("WMO geometry preparation cancelled");
			}

			const auto compatible = [&root](auto first, auto next) {
				if (next >= root.header().materialCount) {
					return false;
				}

				const auto& m = root.material(next);
				return m.blendMode == 0 && m.shader == 0 && !m.texture1.empty() &&
					m.flags == root.material(first).flags;
			};
			const auto run = remaining.first(collect_palette(compatible, remaining, this->meshIndices, slots, palette));
			remaining = remaining.subspan(run.size());
			auto section = run.front();
			const auto& last = run.back();
			section.indexCount = last.firstIndex + last.indexCount - section.firstIndex;

			if (palette.size() > 1) {
				const auto entry = std::ranges::find(this->texturePalettes, palette);
				const auto index = static_cast<std::size_t>(entry - this->texturePalettes.begin());

				if (index >= std::numeric_limits<std::uint32_t>::max() - root.header().materialCount) {
					throw std::overflow_error("WMO palette count exceeds the material range");
				}

				if (entry == this->texturePalettes.end()) {
					this->texturePalettes.push_back(palette);
				}

				section.material = root.header().materialCount + static_cast<std::uint32_t>(index);
			} else if (section.material >= root.header().materialCount) {
				section.material = std::numeric_limits<std::uint32_t>::max();
			}

			distant.clear();
			bool simplified = false;

			if (extent > 0.0F) {
				for (const auto& part : run) {
					auto indices = this->section_indices(part, 0);

					if (indices.size() >= 96 && indices.size() % 3 == 0 &&
						part.material < root.header().materialCount && root.material(part.material).blendMode <= 1) {
						const auto vertices = this->vertices().subspan(part.firstVertex);
						indices = simplify_wmo_section(vertices.first(std::min<std::size_t>(65536, vertices.size())),
							indices, extent, reduced, cluster.distantError);
					}

					if (!simplified && indices.size() != part.indexCount) {
						const auto prefix = this->indices().subspan(section.firstIndex,
							part.firstIndex - section.firstIndex);
						distant.assign(prefix.begin(), prefix.end());
						simplified = true;
					}

					if (simplified) {
						distant.insert(distant.end(), indices.begin(), indices.end());
					}
				}
			}

			if (simplified) {
				if (distant.size() > std::numeric_limits<std::uint32_t>::max() - this->meshIndices.size() ||
					this->distantSections.size() >= std::numeric_limits<std::uint32_t>::max() - source.size()) {
					throw std::overflow_error("WMO distant mesh exceeds the draw range");
				}

				section.distantSection = static_cast<std::uint32_t>(this->distantSections.size());
				this->distantSections.push_back(
					{static_cast<std::uint32_t>(this->meshIndices.size()), static_cast<std::uint32_t>(distant.size()),
						section.firstVertex, section.material, 0});
				this->meshIndices.insert(this->meshIndices.end(), distant.begin(), distant.end());
			}

			this->meshSections.push_back(section);
		}

		cluster.sectionCount = static_cast<std::uint32_t>(this->meshSections.size()) - cluster.firstSection;
	}

	for (auto& section : this->meshSections) {
		if (section.distantSection) {
			auto& far = this->distantSections[*section.distantSection];
			*section.distantSection += static_cast<std::uint32_t>(this->meshSections.size());
			far.meshSection = *section.distantSection;
		}
	}

	for (std::size_t i = 0; i < slots.size(); ++i) {
		if (slots[i] >= 0) {
			this->meshVertices[i].textures[0] = static_cast<std::uint8_t>(slots[i]);
		}
	}
}

MapObjectGeometry::MapObjectGeometry(M2& model, bool simplify, bool preserveBranches) :
	meshIndices(std::move(model.indices)) {
	if (model.vertices.empty() || model.batches.empty()) {
		return;
	}

	const auto firstPosition = model.vertices.front().position;
	RenderClusterBounds bounds {firstPosition, firstPosition};

	if (model.animationBounds) {
		bounds.expand(model.animationBounds->minimum, model.animationBounds->maximum);
	}

	this->meshVertices.reserve(model.vertices.size());

	for (const auto& vertex : model.vertices) {
		const auto influence = model.animation.billboards ? model.animation.vertexInfluences[meshVertices.size()] : 0U;
		const auto p = vertex.position;
		bounds.expand(p, p);
		this->meshVertices.push_back(MeshVertex {
			.position = p,
			.normal =
				{encode_normal(vertex.normal.x), encode_normal(vertex.normal.y), encode_normal(vertex.normal.z), 0},
			.textureCoordinates = vertex.uv,
			.textures = std::bit_cast<std::array<std::uint8_t, 4>>(influence << 8),
			.material = glm::packHalf2x16({vertex.uv2[0], vertex.uv2[1]})
		});
	}

	this->simplified.reserve(model.batches.size());
	std::vector<std::uint16_t> reduced;

	for (const auto& batch : model.batches) {
		const auto section = static_cast<std::uint32_t>(this->meshSections.size());
		this->meshSections.push_back({batch.firstIndex, batch.indexCount, 0, section, section});

		if (!simplify) {
			continue;
		}

		auto& ranges = this->simplified.emplace_back();

		for (std::size_t lod = 0; lod < ranges.size(); ++lod) {
			auto& range = ranges[lod];
			range = {batch.firstIndex, batch.indexCount};
			constexpr std::array<unsigned, 3> Reduction {6, 32, 96};
			constexpr std::array<float, 3> ErrorLimit {0.035F, 0.16F, 0.25F};
			const bool last = lod + 1 == ranges.size();
			const bool cutout = batch.blend == 1;

			if (batch.indexCount < 36 || (preserveBranches && batch.blend > 1)) {
				continue;
			}

			reduced.resize(batch.indexCount);
			constexpr std::array<float, 5> ordinaryWeights {0.1F, 0.1F, 0.1F, 0.2F, 0.2F};
			constexpr std::array<float, 5> leafWeights {1, 1, 1, 4, 4};
			const auto& weights = cutout ? leafWeights : ordinaryWeights;
			static_assert(offsetof(M2::Vertex, uv) == offsetof(M2::Vertex, normal) + sizeof(float) * 3);
			const auto& vertex = model.vertices.front();
			float error = 0;
			const auto size = meshopt_simplifyWithAttributes(reduced.data(), meshIndices.data() + batch.firstIndex,
				batch.indexCount, &vertex.position.x, model.vertices.size(), sizeof(vertex), &vertex.normal.x,
				sizeof(vertex), weights.data(), weights.size(), nullptr,
				std::max<std::size_t>(6, batch.indexCount / Reduction[lod]), cutout ? 0.002F : ErrorLimit[lod],
				meshopt_SimplifySparse |
					((cutout || (last && batch.blend != 0)) ? meshopt_SimplifyLockBorder : meshopt_SimplifyPermissive) |
					(lod && !cutout && !preserveBranches && (!last || batch.blend == 0) ? meshopt_SimplifyPrune : 0),
				&error);

			if (last) {
				range = ranges[lod - 1];
				this->detailErrors[lod] = std::max(this->detailErrors[lod], this->detailErrors[lod - 1]);
			}

			if (size && size < range.count) {
				this->detailErrors[lod] = std::max(this->detailErrors[lod], error);

				if (meshIndices.size() + size > std::numeric_limits<std::uint32_t>::max()) {
					throw std::overflow_error("M2 LOD index range overflow");
				}

				range = {static_cast<std::uint32_t>(meshIndices.size()), static_cast<std::uint32_t>(size)};
				meshIndices.insert(meshIndices.end(), reduced.begin(), reduced.begin() + size);
			}
		}
	}

	if (model.batches.size() > 1) {
		this->pack_doodad_sections(model);
	}

	this->renderClusters.push_back(
		{bounds.minimum, bounds.maximum, 0, static_cast<std::uint32_t>(this->meshSections.size())});
}

void MapObjectGeometry::pack_doodad_sections(const M2& model) {
	const auto compatible = [&model](auto first, auto next) {
		const auto& a = model.batches[first];
		const auto& b = model.batches[next];
		return b.blend <= 1 && b.blend == a.blend && b.flags == a.flags && !b.texture.empty() && a.texture2.empty() &&
			b.texture2.empty() && !a.layer && !b.layer && a.shader == b.shader && a.wrap == b.wrap;
	};
	std::vector<std::int8_t> slots(this->meshVertices.size(), -1);
	std::vector<std::uint32_t> palette;
	auto remaining = std::span(this->meshSections);
	std::size_t written = 0;

	while (!remaining.empty()) {
		const auto run = remaining.first(collect_palette(compatible, remaining, this->meshIndices, slots, palette));
		remaining = remaining.subspan(run.size());
		auto section = run.front();
		std::array<IndexRange, DoodadLevels - 1> ranges {};

		if (!this->simplified.empty()) {
			ranges = this->simplified[section.meshSection];
		}

		if (run.size() > 1) {
			if (this->texturePalettes.size() >= std::numeric_limits<std::uint32_t>::max() - model.batches.size()) {
				throw std::overflow_error("M2 palette count exceeds the material range");
			}

			section.material = static_cast<std::uint32_t>(model.batches.size() + this->texturePalettes.size());
			this->texturePalettes.push_back(palette);

			for (std::size_t lod = 0; lod < this->detail_levels(); ++lod) {
				const auto start = this->meshIndices.size();
				std::vector<std::uint16_t> merged;

				for (const auto& part : run) {
					const auto indices = this->section_indices(part, lod);

					if (indices.size() > std::numeric_limits<std::uint32_t>::max() - start - merged.size()) {
						throw std::overflow_error("M2 palette indices exceed the draw range");
					}

					merged.insert(merged.end(), indices.begin(), indices.end());
				}

				this->meshIndices.insert(this->meshIndices.end(), merged.begin(), merged.end());
				const IndexRange range {static_cast<std::uint32_t>(start), static_cast<std::uint32_t>(merged.size())};

				if (lod == 0) {
					section.firstIndex = range.first;
					section.indexCount = range.count;
				} else {
					ranges[lod - 1] = range;
				}
			}
		}

		section.meshSection = static_cast<std::uint32_t>(written);
		this->meshSections[written] = section;

		if (!this->simplified.empty()) {
			this->simplified[written] = ranges;
		}

		++written;
	}

	this->meshSections.resize(written);

	if (!this->simplified.empty()) {
		this->simplified.resize(written);
	}

	for (std::size_t i = 0; i < slots.size(); ++i) {
		if (slots[i] >= 0) {
			this->meshVertices[i].textures[0] = static_cast<std::uint8_t>(slots[i]);
		}
	}
}

std::span<const std::uint16_t> MapObjectGeometry::section_indices(const MapObjectSection& section,
	const std::size_t level) const {
	if (level == 0) {
		return this->indices().subspan(section.firstIndex, section.indexCount);
	}

	const auto range = this->simplified.at(section.meshSection).at(level - 1);
	return this->indices().subspan(range.first, range.count);
}

std::span<const MeshVertex> MapObjectGeometry::vertices() const noexcept {
	return this->meshVertices;
}

std::span<const std::uint16_t> MapObjectGeometry::indices() const noexcept {
	return this->meshIndices;
}

std::span<const MapObjectSection> MapObjectGeometry::sections() const noexcept {
	return this->meshSections;
}

std::span<const RenderCluster> MapObjectGeometry::clusters() const noexcept {
	return this->renderClusters;
}

}
