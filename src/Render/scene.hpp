#pragma once

#include "ECS/registry.hpp"
#include "Render/camera.hpp"
#include "Render/Cluster/bounds.hpp"
#include "Render/Cluster/instance.hpp"
#include "Render/Cluster/member.hpp"
#include "Render/frame.hpp"
#include "Render/instance.hpp"
#include "Render/light.hpp"
#include "Render/sections.hpp"
#include "Render/visibility.hpp"

#include <concepts>
#include <cstdint>
#include <functional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace Northrend {

class RenderScene final {
public:
	RenderScene();

	[[nodiscard]] Registry& registry() noexcept;
	[[nodiscard]] const Registry& registry() const noexcept;
	[[nodiscard]] const Camera& active_camera() const;
	[[nodiscard]] const DirectionalLight& active_light() const;

	template <typename Callback>
		requires std::invocable<Callback, Camera&>
	void modify_active_camera(Callback&& callback) {
		const bool modified = this->state.modify<Camera>(this->cameraEntity, [&callback](Camera& camera) {
			std::invoke(std::forward<Callback>(callback), camera);
			++camera.revision;
		});

		if (!modified) {
			throw std::runtime_error("Render scene has no active camera");
		}
	}

	template <typename Callback>
		requires std::invocable<Callback, DirectionalLight&>
	void modify_active_light(Callback&& callback) {
		const bool modified = this->state.modify<DirectionalLight>(this->lightEntity,
			[&callback](DirectionalLight& light) {
				std::invoke(std::forward<Callback>(callback), light);
				++light.revision;
			});

		if (!modified) {
			throw std::runtime_error("Render scene has no active directional light");
		}
	}

	[[nodiscard]] RenderFrame frame();

	RenderInstanceGroups& instance_groups() noexcept {
		return this->instanceGroups;
	}

	ClusterOcclusion occlusion;

	// Removing a depth writer can reveal other clusters even when its own bounds do not change.
	void invalidate_occlusion() noexcept {
		occlusion.clear();
		++clustersRevision;
	}

	Entity add_cluster(const RenderClusterBounds& bounds) {
		const auto entity = state.create();

		try {
			state.emplace<RenderClusterBounds>(entity, bounds);
		} catch (...) {
			state.destroy(entity);
			throw;
		}

		return entity;
	}

private:
	void refresh_instances();

	RenderInstanceGroups instanceGroups;
	Registry state;
	flecs::query<const RenderInstance> instanceQuery;
	flecs::query<const RenderVisibility> visibilityQuery;
	flecs::query<const RenderClusterBounds> clusterQuery;
	flecs::query<const RenderClusterMember> clusterMemberQuery;
	flecs::query<const RenderSections> sectionQuery;
	Entity cameraEntity;
	Entity lightEntity;
	std::vector<RenderInstance> instances;
	std::vector<std::uint8_t> instanceVisibility;
	std::vector<RenderClusterInstance> clusters;
	std::vector<std::uint32_t> clusterReferences;
	std::vector<std::pair<std::uint32_t, std::uint32_t>> clusterMemberships;
	std::vector<RenderSections> sections;
	std::vector<std::size_t> instanceIndices;
	std::vector<std::size_t> clusterIndices;
	std::uint64_t instancesRevision = 0;
	std::uint64_t visibilityRevision = 0;
	std::uint64_t clustersRevision = 0;
	std::uint64_t sectionsRevision = 0;
	Camera cachedCamera;
	Matrix4 cachedView;
	std::uint64_t cachedCameraRevision = 0;
};

}
