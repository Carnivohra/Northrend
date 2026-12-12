#include "Render/scene.hpp"

#ifdef NORTHREND_GPU_PROFILING
#include "Debug/timing.hpp"

#include <chrono>
#endif

#include <cstddef>
#include <limits>
#include <ranges>

namespace Northrend {

RenderScene::RenderScene() :
	instanceQuery(this->state.tracked_query<const RenderInstance>()),
	visibilityQuery(this->state.tracked_query<const RenderVisibility>()),
	clusterQuery(this->state.tracked_query<const RenderClusterBounds>()),
	clusterMemberQuery(this->state.tracked_query<const RenderClusterMember>()),
	sectionQuery(this->state.tracked_query<const RenderSections>()) {
	this->cameraEntity = this->state.create();
	const Camera& camera = this->state.emplace<Camera>(this->cameraEntity);
	this->cachedCamera = camera;
	this->cachedView = camera.view();
	this->cachedCameraRevision = camera.revision;
	this->lightEntity = this->state.create();
	this->state.emplace<DirectionalLight>(this->lightEntity);
}

Registry& RenderScene::registry() noexcept {
	return this->state;
}

const Registry& RenderScene::registry() const noexcept {
	return this->state;
}

const Camera& RenderScene::active_camera() const {
	const Camera* camera = this->state.get<Camera>(this->cameraEntity);

	if (!camera) {
		throw std::runtime_error("Render scene has no active camera");
	}

	return *camera;
}

const DirectionalLight& RenderScene::active_light() const {
	const DirectionalLight* light = this->state.get<DirectionalLight>(this->lightEntity);

	if (!light) {
		throw std::runtime_error("Render scene has no active directional light");
	}

	return *light;
}

RenderFrame RenderScene::frame() {
	this->refresh_instances();

	const Camera& camera = this->active_camera();
	const DirectionalLight& light = this->active_light();

	if (camera.revision != this->cachedCameraRevision) {
		this->cachedCamera = camera;
		this->cachedView = camera.view();
		this->cachedCameraRevision = camera.revision;
	}

	return {
		.instances = this->instances,
		.instanceVisibility = this->instanceVisibility,
		.clusters = this->clusters,
		.clusterReferences = this->clusterReferences,
		.sections = this->sections,
		.instancesRevision = this->instancesRevision,
		.visibilityRevision = this->visibilityRevision,
		.clustersRevision = this->clustersRevision,
		.sectionsRevision = this->sectionsRevision,
		.occlusion = this->occlusion,
		.groups = this->instanceGroups,
		.camera = this->cachedCamera,
		.view = this->cachedView,
		.cameraRevision = this->cachedCameraRevision,
		.light = light
	};
}

void RenderScene::refresh_instances() {
	const bool instancesChanged = this->instanceQuery.changed();
	bool visibilityChanged = this->visibilityQuery.changed();
	const bool clustersChanged = this->clusterQuery.changed();
	const bool clusterMembersChanged = this->clusterMemberQuery.changed();
	const bool sectionsChanged = this->sectionQuery.changed();

	if (!instancesChanged && !visibilityChanged && !clustersChanged && !clusterMembersChanged && !sectionsChanged) {
		return;
	}

#ifdef NORTHREND_GPU_PROFILING
	static Timing snapshotTiming;
	const auto snapshotStart = std::chrono::steady_clock::now();
#endif

	if (instancesChanged) {
		this->instances.clear();
		this->instanceIndices.clear();

		const std::size_t instanceCount = static_cast<std::size_t>(this->instanceQuery.count());

		if (this->instances.capacity() < instanceCount) {
			this->instances.reserve(instanceCount);
		}

		this->instanceQuery.run([this](flecs::iter& iterator) {
			while (iterator.next()) {
				const auto field = iterator.field<const RenderInstance>(0);
				const std::size_t count = iterator.count();

				if (count == 0) {
					continue;
				}

				for (std::size_t index = 0; index < count; ++index) {
					const std::size_t entity = static_cast<std::size_t>(iterator.entity(index).id() & ECS_ENTITY_MASK);
					const std::size_t destination = this->instances.size();

					if (entity >= this->instanceIndices.size()) {
						this->instanceIndices.resize(entity + 1, 0);
					}

					this->instances.push_back(field[index]);
					this->instanceIndices[entity] = destination + 1;
				}
			}
		});

		this->instanceVisibility.assign(this->instances.size(), true);
		visibilityChanged = true;
		++this->instancesRevision;
	}

	if (visibilityChanged) {
		if (!instancesChanged) {
			this->instanceVisibility.assign(this->instances.size(), true);
		}

		this->visibilityQuery.run([this](flecs::iter& iterator) {
			while (iterator.next()) {
				const auto field = iterator.field<const RenderVisibility>(0);

				for (std::size_t index = 0; index < iterator.count(); ++index) {
					const std::size_t entity = static_cast<std::size_t>(iterator.entity(index).id() & ECS_ENTITY_MASK);

					if (entity < this->instanceIndices.size() && this->instanceIndices[entity] != 0) {
						this->instanceVisibility[this->instanceIndices[entity] - 1] = field[index].visible;
					}
				}
			}
		});

		++this->visibilityRevision;
	}

	if (clustersChanged) {
		this->clusters.clear();
		this->clusterIndices.clear();
		const std::size_t clusterCount = static_cast<std::size_t>(this->clusterQuery.count());
		this->clusters.reserve(clusterCount);
		this->clusterQuery.run([this](flecs::iter& iterator) {
			while (iterator.next()) {
				const auto field = iterator.field<const RenderClusterBounds>(0);

				for (std::size_t index = 0; index < iterator.count(); ++index) {
					const std::size_t entity = static_cast<std::size_t>(iterator.entity(index).id() & ECS_ENTITY_MASK);
					const std::size_t destination = this->clusters.size();

					if (entity >= this->clusterIndices.size()) {
						this->clusterIndices.resize(entity + 1, 0);
					}

					this->clusters.push_back(RenderClusterInstance {
						.minimum = field[index].minimum,
						.maximum = field[index].maximum,
						.entity = iterator.entity(index).id(),
						.firstReference = 0,
						.referenceCount = 0
					});
					this->clusterIndices[entity] = destination + 1;
				}
			}
		});
	}

	if (instancesChanged || clustersChanged || clusterMembersChanged) {
		this->clusterMemberships.clear();
		this->clusterMemberships.reserve(static_cast<std::size_t>(this->clusterMemberQuery.count()));

		for (auto& cluster : this->clusters) {
			cluster.referenceCount = 0;
		}

		this->clusterMemberQuery.run([this](flecs::iter& iterator) {
			while (iterator.next()) {
				const auto field = iterator.field<const RenderClusterMember>(0);

				for (std::size_t index = 0; index < iterator.count(); ++index) {
					const std::size_t entity = static_cast<std::size_t>(iterator.entity(index).id() & ECS_ENTITY_MASK);
					const std::size_t cluster = static_cast<std::size_t>(field[index].cluster.id() & ECS_ENTITY_MASK);

					if (entity >= this->instanceIndices.size() || this->instanceIndices[entity] == 0 ||
						cluster >= this->clusterIndices.size() || this->clusterIndices[cluster] == 0) {
						continue;
					}

					const std::size_t instanceIndex = this->instanceIndices[entity] - 1;
					const std::size_t clusterIndex = this->clusterIndices[cluster] - 1;

					if (instanceIndex >= std::numeric_limits<std::uint32_t>::max() ||
						clusterIndex >= std::numeric_limits<std::uint32_t>::max()) {
						throw std::overflow_error("Render cluster reference exceeds the frame index range");
					}

					auto& count = this->clusters[clusterIndex].referenceCount;

					if (count == std::numeric_limits<std::uint32_t>::max()) {
						throw std::overflow_error("Render cluster contains too many instance references");
					}

					++count;
					this->clusterMemberships.emplace_back(static_cast<std::uint32_t>(clusterIndex),
						static_cast<std::uint32_t>(instanceIndex));
				}
			}
		});

		std::uint32_t referenceEnd = 0;

		for (RenderClusterInstance& cluster : this->clusters) {
			if (cluster.referenceCount > std::numeric_limits<std::uint32_t>::max() - referenceEnd) {
				throw std::overflow_error("Render cluster references exceed the frame index range");
			}

			referenceEnd += cluster.referenceCount;
			cluster.firstReference = referenceEnd;
		}

		this->clusterReferences.resize(referenceEnd);

		for (const auto [cluster, instance] : std::views::reverse(this->clusterMemberships)) {
			this->clusterReferences[--this->clusters[cluster].firstReference] = instance;
		}

		++this->clustersRevision;
	}

	if (sectionsChanged) {
		this->sections.clear();

		const std::size_t sectionCount = static_cast<std::size_t>(this->sectionQuery.count());

		if (this->sections.capacity() < sectionCount) {
			this->sections.reserve(sectionCount);
		}

		this->sectionQuery.run([this](flecs::iter& iterator) {
			while (iterator.next()) {
				const auto field = iterator.field<const RenderSections>(0);
				const std::size_t count = iterator.count();

				for (std::size_t index = 0; index < count; ++index) {
					if (field[index].visibility != 0) {
						this->sections.push_back(field[index]);
					}
				}
			}
		});

		++this->sectionsRevision;
	}

#ifdef NORTHREND_GPU_PROFILING
	const auto snapshotEnd = std::chrono::steady_clock::now();
	const double milliseconds = std::chrono::duration<double, std::milli>(snapshotEnd - snapshotStart).count();

	if (const auto summary = snapshotTiming.record(milliseconds)) {
		Timing::write("CPU scene snapshot", *summary);
	}
#endif
}

}
