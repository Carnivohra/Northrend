#include "World/Map/Object/geometry.hpp"

#include "Asset/Format/M2/m2.hpp"
#include "Asset/Format/WMO/group.hpp"
#include "Asset/Format/WMO/wmo.hpp"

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

MapObjectGeometry::MapObjectGeometry(M2& model) : meshIndices(std::move(model.indices)) {
	if (model.vertices.empty() || model.batches.empty()) {
		return;
	}
	Vector3 minimum = model.vertices.front().position;
	Vector3 maximum = minimum;
	this->meshVertices.reserve(model.vertices.size());
	for (const auto& vertex : model.vertices) {
		const auto p = vertex.position;
		minimum = {std::min(minimum.x, p.x), std::min(minimum.y, p.y), std::min(minimum.z, p.z)};
		maximum = {std::max(maximum.x, p.x), std::max(maximum.y, p.y), std::max(maximum.z, p.z)};
		this->meshVertices.push_back(MeshVertex {
			.position = p,
			.normal =
				{encode_normal(vertex.normal.x), encode_normal(vertex.normal.y), encode_normal(vertex.normal.z), 0},
			.textureCoordinates = vertex.uv
		});
	}
	this->simplified.reserve(model.batches.size());
	std::vector<std::uint16_t> reduced;
	for (const auto& batch : model.batches) {
		auto& ranges = this->simplified.emplace_back();
		for (std::size_t lod = 0; lod < ranges.size(); ++lod) {
			auto& range = ranges[lod];
			range = {batch.firstIndex, batch.indexCount};
			if (batch.indexCount < 36) {
				continue;
			}
			reduced.resize(batch.indexCount);
			constexpr std::array<float, 5> weights {0.1F, 0.1F, 0.1F, 0.2F, 0.2F};
			static_assert(offsetof(M2::Vertex, uv) == offsetof(M2::Vertex, normal) + sizeof(float) * 3);
			const auto& vertex = model.vertices.front();
			float error = 0;
			const auto size = meshopt_simplifyWithAttributes(reduced.data(), meshIndices.data() + batch.firstIndex,
				batch.indexCount, &vertex.position.x, model.vertices.size(), sizeof(vertex), &vertex.normal.x,
				sizeof(vertex), weights.data(), weights.size(), nullptr,
				std::max<std::size_t>(6, batch.indexCount / (lod ? 32 : 6)), lod ? 0.16F : 0.035F,
				meshopt_SimplifyPermissive | meshopt_SimplifySparse | (lod ? meshopt_SimplifyPrune : 0), &error);
			if (size && size < batch.indexCount) {
				this->detailErrors[lod] = std::max(this->detailErrors[lod], error);
				if (meshIndices.size() + size > std::numeric_limits<std::uint32_t>::max()) {
					throw std::overflow_error("M2 LOD index range overflow");
				}
				range = {static_cast<std::uint32_t>(meshIndices.size()), static_cast<std::uint32_t>(size)};
				meshIndices.insert(meshIndices.end(), reduced.begin(), reduced.begin() + size);
			}
		}
		const auto section = static_cast<std::uint32_t>(this->meshSections.size());
		this->meshSections.push_back({batch.firstIndex, batch.indexCount, 0, section, section});
	}
	this->renderClusters.push_back({minimum, maximum, 0, static_cast<std::uint32_t>(this->meshSections.size())});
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
