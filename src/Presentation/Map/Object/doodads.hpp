#pragma once

#include "Render/instances.hpp"
#include "Render/camera.hpp"
#include "World/Map/Object/geometry.hpp"

#include <array>
#include <unordered_map>
#include <vector>

namespace Northrend {

class PresentationMapObjectResource;
struct MapObjectPlacement;
class MapVisibility;

struct DoodadSlot final {
	std::size_t tile;
	std::size_t index;
};

class PresentationDoodads final {
public:
	void add(const PresentationMapObjectResource& resource, const MapObjectPlacement& placement, std::size_t tile,
		DoodadSlot& slot, MapVisibility& tiles);
	void remove(const PresentationMapObjectResource& resource, DoodadSlot slot, MapVisibility& tiles);
	void update(RenderInstanceGroups& output, const MapVisibility& tiles, const Camera& camera, int width, int height);

private:
	void build_blended(RenderInstanceGroups& output, const Camera& camera, float slope, float aspect);

	struct Placement {
		Vector3 minimum, maximum, center;
		float diameter;
		Matrix4 transform;
		DoodadSlot* slot;
	};
	struct Cell {
		explicit Cell(const Placement& first) : minimum(first.minimum), maximum(first.maximum), placements {first} {}
		Vector3 minimum, maximum;
		std::vector<Placement> placements;
	};
	struct Visible {
		const Placement* placement;
		float depth;
	};
	struct Model {
		explicit Model(const PresentationMapObjectResource& resource);
		std::size_t references = 0;
		std::uint64_t visibilityPass = 0;
		std::array<std::vector<Visible>, MapObjectGeometry::DoodadLevels> visible;
		std::vector<InstancedSection> opaque, blended;
		std::array<float, MapObjectGeometry::DoodadLevels - 1> detailPixels;
	};
	struct Transparent {
		float depth;
		const Placement* placement;
		std::uint32_t layer;
		const Model* model;
		std::uint8_t level;
	};

	std::unordered_map<const PresentationMapObjectResource*, Model> models;
	std::unordered_map<std::size_t, std::unordered_map<Model*, Cell>> cells;
	std::vector<Model*> visibleModels;
	std::vector<Transparent> transparent;
	std::uint64_t visibilityPass = 0;
	Camera lastCamera;
	int lastWidth = 0, lastHeight = 0;
	bool dirty = true;
};
}
