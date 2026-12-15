#pragma once

#include "Render/instances.hpp"
#include "ECS/entity.hpp"
#include "Render/camera.hpp"
#include "Render/Cluster/bounds.hpp"
#include "Render/frustum.hpp"
#include "World/Map/Object/geometry.hpp"

#include <array>
#include <limits>
#include <optional>
#include <unordered_map>
#include <vector>

namespace Northrend {

class PresentationMapObjectResource;
struct MapObjectPlacement;
class MapVisibility;
class RenderScene;
class ClusterOcclusion;
class Renderer;

struct DoodadSlot final {
	std::size_t tile;
	std::size_t index;
};

class PresentationDoodads final {
public:
	void animate(std::uint64_t time, Renderer& renderer);
	void add(PresentationMapObjectResource& resource, const MapObjectPlacement& placement, std::size_t tile,
		DoodadSlot& slot, MapVisibility& tiles, RenderScene& scene);
	void remove(const PresentationMapObjectResource& resource, DoodadSlot slot, MapVisibility& tiles,
		RenderScene& scene);
	void update(RenderInstanceGroups& output, const MapVisibility& tiles, const Camera& camera, int width, int height,
		const ClusterOcclusion& occlusion);

private:
	void build_blended(RenderInstanceGroups& output, const Camera& camera, float slope, float aspect);

	struct Placement {
		Vector3 minimum, maximum, center;
		float diameter;
		float lodExtent;
		Matrix4 transform;
		DoodadSlot* slot;
		std::uint8_t level = 0;
		std::uint64_t visiblePass = 0;
	};

	struct Cell {
		explicit Cell(const Placement& first) : bounds {first.minimum, first.maximum}, placements {first} {}

		RenderClusterBounds bounds;
		std::vector<Placement> placements;
		Entity cluster;
	};

	struct Visible {
		const Placement* placement;
		float depth;
	};

	struct Model {
		explicit Model(PresentationMapObjectResource& resource);
		PresentationMapObjectResource& resource;
		bool fixedDetail;
		std::size_t blendGroup = 0;
		std::size_t references = 0;
		std::uint64_t visibilityPass = 0;
		std::array<std::vector<Visible>, MapObjectGeometry::DoodadLevels> visible;
		std::vector<InstancedSection> opaque, blended;
		InstancedSection impostor {};
		std::vector<const Placement*> distant;
		float sphereScale = 0;
		std::array<float, MapObjectGeometry::DoodadLevels - 1> detailPixels;
	};

	struct Transparent {
		float depth;
		const Placement* placement;
		const Model* model;
		std::uint8_t level;
	};

	static constexpr std::size_t NoNode = std::numeric_limits<std::size_t>::max();

	struct BlendNode {
		std::size_t firstEdge = NoNode;
		std::size_t lastSuccessor = NoNode;
		std::size_t dependencies = 0;
	};

	struct BlendEdge {
		std::size_t successor, next;
	};

	std::vector<BlendNode> blendNodes;
	std::vector<BlendEdge> blendEdges;
	std::vector<std::vector<std::size_t>> readyInstances;
	std::vector<std::size_t> readyGroups;

	std::unordered_map<const PresentationMapObjectResource*, Model> models;
	std::unordered_map<std::size_t, std::unordered_map<Model*, Cell>> cells;
	std::vector<Model*> visibleModels;
	std::vector<PresentationMapObjectResource*> animated;
	std::vector<Transparent> transparent;
	std::uint64_t visibilityPass = 0;
	Camera lastCamera;
	std::optional<Frustum> lastView;
	void invalidate_placement(Vector3 minimum, Vector3 maximum) noexcept;
	int lastWidth = 0, lastHeight = 0;
	std::uint64_t occlusionVersion = 0;
	bool dirty = true;
};

}
