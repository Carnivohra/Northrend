#include "Presentation/Map/Object/instance.hpp"

#include "Math/Glm/matrix.hpp"
#include "World/Map/Object/geometry.hpp"
#include "World/Map/Object/asset.hpp"
#include "Presentation/Map/Object/resource.hpp"
#include "Render/Cluster/bounds.hpp"
#include "Render/Cluster/member.hpp"
#include "Render/frustum.hpp"
#include "Render/instance.hpp"
#include "Render/scene.hpp"
#include "Render/visibility.hpp"
#include "World/Map/Object/placement.hpp"

#include <glm/ext/matrix_transform.hpp>
#include <glm/mat4x4.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace Northrend {

PresentationMapObjectInstance::PresentationMapObjectInstance(std::shared_ptr<const MapObjectAsset> model,
	const MapObjectPlacement& placement) :
	objectModel(std::move(model)), objectTransform(transform(placement)),
	minimumBounds(position({placement.maximum.x, placement.minimum.y, placement.maximum.z})),
	maximumBounds(position({placement.minimum.x, placement.maximum.y, placement.minimum.z})) {
	const std::span<const RenderCluster> clusters = this->objectModel->geometry().clusters();
	this->clusters.reserve(clusters.size());

	for (const RenderCluster& cluster : clusters) {
		const auto [minimum, maximum] = transform_bounds(this->objectTransform, cluster.minimum, cluster.maximum);
		this->clusters.push_back(Cluster {
			.minimum = minimum,
			.maximum = maximum,
			.entity = {},
			.distantError = cluster.distantError * std::abs(placement.scale)
		});
	}
}

const std::shared_ptr<const MapObjectAsset>& PresentationMapObjectInstance::model() const noexcept {
	return this->objectModel;
}

void PresentationMapObjectInstance::publish(const PresentationMapObjectResource& resource, RenderScene& scene) {
	if (!resource.mesh()) {
		return;
	}

	const auto& geometry = this->objectModel->geometry();
	const auto sections = geometry.sections();
	this->entities.reserve(sections.size());

	try {
		for (std::size_t index = 0; index < this->clusters.size(); ++index) {
			Cluster& cluster = this->clusters[index];
			cluster.entity = scene.registry().create();
			scene.registry().emplace<RenderClusterBounds>(cluster.entity,
				RenderClusterBounds {.minimum = cluster.minimum, .maximum = cluster.maximum});
			cluster.firstEntity = this->entities.size();
			const RenderCluster& source = geometry.clusters()[index];
			const std::size_t end = static_cast<std::size_t>(source.firstSection) + source.sectionCount;

			for (std::size_t section = source.firstSection; section < end; ++section) {
				const MaterialHandle material = resource.material(sections[section].material);

				if (!material) {
					continue;
				}

				const Entity entity = scene.registry().create();
				this->entities.push_back(
					{entity, sections[section].meshSection,
						sections[section].distantSection.value_or(sections[section].meshSection)});
				scene.registry().emplace<RenderInstance>(entity,
					RenderInstance {
						.mesh = resource.mesh(),
						.material = material,
						.transform = this->objectTransform,
						.section = sections[section].meshSection
					});
				scene.registry().emplace<RenderClusterMember>(entity, RenderClusterMember {.cluster = cluster.entity});
				scene.registry().emplace<RenderVisibility>(entity, RenderVisibility {.visible = false});
			}

			cluster.entityCount = this->entities.size() - cluster.firstEntity;
		}
	} catch (...) {
		this->remove(scene);
		throw;
	}
}

void PresentationMapObjectInstance::remove(RenderScene& scene) {
	for (const auto& section : this->entities) {
		scene.registry().destroy(section.entity);
	}

	this->entities.clear();

	for (Cluster& cluster : this->clusters) {
		if (cluster.entity) {
			scene.registry().destroy(cluster.entity);
			cluster.entity = {};
		}

		cluster.entityCount = 0;
		cluster.visible = false;
		cluster.distant = false;
	}

	this->inView = false;
}

std::size_t PresentationMapObjectInstance::update_visibility(const Frustum& frustum, const bool inView,
	const MapObjectLodView& view, RenderScene& scene) {
	if (!inView && !this->inView) {
		return 0;
	}

	std::size_t visibleSections = 0;

	for (Cluster& cluster : this->clusters) {
		const bool visible = inView && frustum.intersects(cluster.minimum, cluster.maximum);

		if (visible) {
			visibleSections += cluster.entityCount;
		}

		bool distant = cluster.distant;

		if (visible && cluster.distantError > 0.0F) {
			const RenderClusterBounds bounds {cluster.minimum, cluster.maximum};
			const float depth = bounds.nearest_depth(view.position, view.forward);
			const float pixelThreshold = cluster.distant ? 1.25F : 0.8F;
			distant = cluster.distantError * view.focalLength < depth * pixelThreshold;
		}

		if (visible == cluster.visible && distant == cluster.distant) {
			continue;
		}

		for (std::size_t i = cluster.firstEntity; i < cluster.firstEntity + cluster.entityCount; ++i) {
			const auto& section = this->entities[i];

			if (distant != cluster.distant && section.nearSection != section.farSection) {
				if (!scene.registry().modify<RenderInstance>(section.entity, [&](RenderInstance& instance) {
						instance.section = distant ? section.farSection : section.nearSection;
					})) {
					throw std::runtime_error("WMO render instance is missing");
				}
			}

			if (visible == cluster.visible) {
				continue;
			}

			const bool modified = scene.registry().modify<RenderVisibility>(section.entity,
				[visible](RenderVisibility& visibility) { visibility.visible = visible; });

			if (!modified) {
				throw std::runtime_error("WMO render instance is missing");
			}
		}

		cluster.visible = visible;
		cluster.distant = distant;
	}

	this->inView = inView;
	return visibleSections;
}

Vector3 PresentationMapObjectInstance::position(const Vector3& source) noexcept {
	static constexpr float MapCenter = 17066.666F;
	return Vector3 {.x = MapCenter - source.z, .y = MapCenter - source.x, .z = source.y};
}

Matrix4 PresentationMapObjectInstance::transform(const MapObjectPlacement& placement) noexcept {
	const Vector3 translation = position(placement.position);
	const float radians = std::numbers::pi_v<float> / 180.0F;
	glm::mat4 result(1.0F);
	result = glm::translate(result, glm::vec3(translation.x, translation.y, translation.z));
	result = glm::rotate(result, placement.rotation.y * radians + std::numbers::pi_v<float>, glm::vec3(0, 0, 1));
	result = glm::rotate(result, placement.rotation.x * radians, glm::vec3(0, 1, 0));
	result = glm::rotate(result, placement.rotation.z * radians, glm::vec3(1, 0, 0));
	result = glm::scale(result, glm::vec3(placement.scale));
	return from_glm(result);
}

std::pair<Vector3, Vector3> PresentationMapObjectInstance::transform_bounds(const Matrix4& transform,
	const Vector3& minimum, const Vector3& maximum) noexcept {
	const Vector3 normalizedMinimum {
		.x = std::min(minimum.x, maximum.x),
		.y = std::min(minimum.y, maximum.y),
		.z = std::min(minimum.z, maximum.z)
	};
	const Vector3 normalizedMaximum {
		.x = std::max(minimum.x, maximum.x),
		.y = std::max(minimum.y, maximum.y),
		.z = std::max(minimum.z, maximum.z)
	};
	const Vector3 center {
		.x = (normalizedMinimum.x + normalizedMaximum.x) * 0.5F,
		.y = (normalizedMinimum.y + normalizedMaximum.y) * 0.5F,
		.z = (normalizedMinimum.z + normalizedMaximum.z) * 0.5F
	};
	const Vector3 extent {
		.x = (normalizedMaximum.x - normalizedMinimum.x) * 0.5F,
		.y = (normalizedMaximum.y - normalizedMinimum.y) * 0.5F,
		.z = (normalizedMaximum.z - normalizedMinimum.z) * 0.5F
	};
	const Vector3 transformedCenter {
		.x = transform.values[0] * center.x + transform.values[4] * center.y + transform.values[8] * center.z +
			transform.values[12],
		.y = transform.values[1] * center.x + transform.values[5] * center.y + transform.values[9] * center.z +
			transform.values[13],
		.z = transform.values[2] * center.x + transform.values[6] * center.y + transform.values[10] * center.z +
			transform.values[14]
	};
	const Vector3 transformedExtent {
		.x = std::abs(transform.values[0]) * extent.x + std::abs(transform.values[4]) * extent.y +
			std::abs(transform.values[8]) * extent.z,
		.y = std::abs(transform.values[1]) * extent.x + std::abs(transform.values[5]) * extent.y +
			std::abs(transform.values[9]) * extent.z,
		.z = std::abs(transform.values[2]) * extent.x + std::abs(transform.values[6]) * extent.y +
			std::abs(transform.values[10]) * extent.z
	};

	return {
		Vector3 {
			.x = transformedCenter.x - transformedExtent.x,
			.y = transformedCenter.y - transformedExtent.y,
			.z = transformedCenter.z - transformedExtent.z
		},
		Vector3 {
			.x = transformedCenter.x + transformedExtent.x,
			.y = transformedCenter.y + transformedExtent.y,
			.z = transformedCenter.z + transformedExtent.z
		}
	};
}

}
