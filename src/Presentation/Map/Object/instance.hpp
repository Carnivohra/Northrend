#pragma once

#include "ECS/entity.hpp"
#include "Math/matrix.hpp"
#include "Math/vector.hpp"

#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

namespace Northrend {

struct MapObjectPlacement;
class PresentationDoodads;
class Frustum;
class RenderScene;
class PresentationMapObjectResource;
class MapObjectAsset;

struct MapObjectLodView final {
	Vector3 position;
	Vector3 forward;
	float focalLength;
};

class PresentationMapObjectInstance final {
public:
	PresentationMapObjectInstance(std::shared_ptr<const MapObjectAsset> model, const MapObjectPlacement& placement);

	[[nodiscard]] const std::shared_ptr<const MapObjectAsset>& model() const noexcept;

	[[nodiscard]] const Vector3& minimum() const noexcept {
		return this->minimumBounds;
	}

	[[nodiscard]] const Vector3& maximum() const noexcept {
		return this->maximumBounds;
	}

	void publish(const PresentationMapObjectResource& resource, RenderScene& scene);
	void remove(RenderScene& scene);
	[[nodiscard]] std::size_t update_visibility(const Frustum& frustum, bool inView, const MapObjectLodView& view,
		RenderScene& scene);

	[[nodiscard]] std::size_t section_count() const noexcept {
		return this->entities.size();
	}

private:
	friend class PresentationDoodads;

	struct Cluster final {
		Vector3 minimum;
		Vector3 maximum;
		Entity entity;
		std::size_t firstEntity = 0;
		std::size_t entityCount = 0;
		float distantError = 0.0F;
		bool distant = false;
		bool visible = false;
	};

	[[nodiscard]] static Vector3 position(const Vector3& source) noexcept;
	[[nodiscard]] static Matrix4 transform(const MapObjectPlacement& placement) noexcept;
	[[nodiscard]] static std::pair<Vector3, Vector3> transform_bounds(const Matrix4& transform, const Vector3& minimum,
		const Vector3& maximum) noexcept;

	std::shared_ptr<const MapObjectAsset> objectModel;
	Matrix4 objectTransform;
	Vector3 minimumBounds;
	Vector3 maximumBounds;
	std::vector<Cluster> clusters;

	struct SectionEntity {
		Entity entity;
		std::uint32_t nearSection, farSection;
	};

	std::vector<SectionEntity> entities;
	bool inView = false;
};

}
