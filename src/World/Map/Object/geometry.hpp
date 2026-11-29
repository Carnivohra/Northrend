#pragma once

#include "Render/cluster.hpp"
#include "Render/Mesh/vertex.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stop_token>
#include <vector>

namespace Northrend {

struct M2;
class Wmo;
class WmoGroup;

struct MapObjectSection final {
	std::uint32_t firstIndex;
	std::uint32_t indexCount;
	std::uint32_t firstVertex;
	std::uint32_t material;
	std::uint32_t meshSection;
};

class MapObjectGeometry final {
public:
	explicit MapObjectGeometry(M2& model);
	MapObjectGeometry(const Wmo& root, std::span<const WmoGroup> groups, std::stop_token stopToken);

	[[nodiscard]] std::span<const MeshVertex> vertices() const noexcept;
	[[nodiscard]] std::span<const std::uint16_t> indices() const noexcept;
	[[nodiscard]] std::span<const MapObjectSection> sections() const noexcept;
	static constexpr std::size_t DoodadLevels = 3;
	[[nodiscard]] const std::array<float, DoodadLevels - 1>& detail_errors() const noexcept {
		return this->detailErrors;
	}
	[[nodiscard]] std::size_t detail_levels() const noexcept {
		return this->simplified.empty() ? 1 : DoodadLevels;
	}
	[[nodiscard]] std::span<const std::uint16_t> section_indices(const MapObjectSection& section,
		std::size_t level) const;
	[[nodiscard]] std::span<const RenderCluster> clusters() const noexcept;

private:
	[[nodiscard]] static std::int8_t encode_normal(float value) noexcept;

	struct IndexRange {
		std::uint32_t first, count;
	};
	std::array<float, DoodadLevels - 1> detailErrors {};
	std::vector<std::array<IndexRange, DoodadLevels - 1>> simplified;
	std::vector<MeshVertex> meshVertices;
	std::vector<std::uint16_t> meshIndices;
	std::vector<MapObjectSection> meshSections;
	std::vector<RenderCluster> renderClusters;
};

}
