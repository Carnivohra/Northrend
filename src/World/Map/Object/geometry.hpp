#pragma once

#include "Render/cluster.hpp"
#include "Render/Mesh/vertex.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <stop_token>
#include <vector>

namespace Northrend {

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
	MapObjectGeometry(const Wmo& root, std::span<const WmoGroup> groups, std::stop_token stopToken);

	[[nodiscard]] std::span<const MeshVertex> vertices() const noexcept;
	[[nodiscard]] std::span<const std::uint16_t> indices() const noexcept;
	[[nodiscard]] std::span<const MapObjectSection> sections() const noexcept;
	[[nodiscard]] std::span<const RenderCluster> clusters() const noexcept;

private:
	[[nodiscard]] static std::int8_t encode_normal(float value) noexcept;

	std::vector<MeshVertex> meshVertices;
	std::vector<std::uint16_t> meshIndices;
	std::vector<MapObjectSection> meshSections;
	std::vector<RenderCluster> renderClusters;
};

}
