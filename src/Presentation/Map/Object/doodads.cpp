#include "Presentation/Map/Object/doodads.hpp"

#include "Presentation/Map/visibility.hpp"
#include "Render/scene.hpp"
#include "Presentation/Map/Object/instance.hpp"
#include "Presentation/Map/Object/resource.hpp"
#include "World/Map/Object/asset.hpp"
#include "World/Map/Object/placement.hpp"

#ifdef NORTHREND_GPU_PROFILING
#include "Debug/interval.hpp"
#include "Debug/log.hpp"
#endif

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace Northrend {

PresentationDoodads::Model::Model(const PresentationMapObjectResource& resource) :
	fixedDetail(resource.model()->geometry().detail_levels() == 1) {
	const auto& asset = *resource.model();
	const auto& geometry = asset.geometry();

	if (resource.impostor_mesh()) {
		impostor = InstancedSection {
			.mesh = resource.impostor_mesh(),
			.material = resource.impostor_material(),
			.section = 0,
			.pipelineKey = InstancedSection::ImpostorPipeline
		};
		const auto& b = geometry.clusters().front();
		const float extent = std::max(
			{b.maximum.x - b.minimum.x, b.maximum.y - b.minimum.y, b.maximum.z - b.minimum.z});
		sphereScale = 2.0F * asset.impostor->radius / extent;
	}

	// Even an exactly planar simplification keeps its original mesh for close views.
	constexpr std::array minimumErrors {0.005F, 0.0125F, 0.09375F};
	static_assert(minimumErrors.size() == MapObjectGeometry::DoodadLevels - 1);

	for (std::size_t i = 0; i < minimumErrors.size(); ++i) {
		this->detailPixels[i] = 0.75F / std::max(geometry.detail_errors()[i], minimumErrors[i]);
	}

	for (const auto& section : geometry.sections()) {
		const auto material = resource.material(section.material);

		if (!material) {
			continue;
		}

		const auto& properties = asset.materials()[section.material < asset.materials().size() ?
				section.material :
				geometry.texture_palettes()[section.material - asset.materials().size()].front()];
		auto& list = properties.blendMode < 2 ? this->opaque : this->blended;
		list.push_back(InstancedSection {
			.mesh = resource.mesh(),
			.material = material,
			.section = section.meshSection,
			.pipelineKey = properties.blendMode * 2 + ((properties.flags & 4U) != 0)
		});
	}
}

void PresentationDoodads::add(const PresentationMapObjectResource& resource, const MapObjectPlacement& placement,
	std::size_t tile, DoodadSlot& slot, MapVisibility& tiles, RenderScene& scene) {
	const auto& geometry = resource.model()->geometry();

	if (!resource.mesh() || geometry.clusters().empty()) {
		return;
	}

	const auto transform = PresentationMapObjectInstance::transform(placement);
	const auto& bounds = geometry.clusters().front();
	const auto [lo, hi] = PresentationMapObjectInstance::transform_bounds(transform, bounds.minimum, bounds.maximum);
	const float x = hi.x - lo.x, y = hi.y - lo.y, z = hi.z - lo.z;
	const Vector3 center {lo.x + x * 0.5F, lo.y + y * 0.5F, lo.z + z * 0.5F};
	// meshoptimizer normalizes error by the longest local axis of the simplified geometry.
	const float lodExtent = std::abs(placement.scale) *
		std::max(
			{bounds.maximum.x - bounds.minimum.x, bounds.maximum.y - bounds.minimum.y,
				bounds.maximum.z - bounds.minimum.z});
	const Placement entry {lo, hi, center, std::sqrt(x * x + y * y + z * z), lodExtent, transform, &slot};

	auto [model, newModel] = models.try_emplace(&resource, resource);

	try {
		auto& tileCells = cells[tile];
		auto [group, inserted] = tileCells.try_emplace(&model->second, entry);
		auto& cell = group->second;

		if (inserted) {
			try {
				cell.cluster = scene.add_cluster({lo, hi});
			} catch (...) {
				tileCells.erase(group);
				throw;
			}
		} else {
			cell.placements.push_back(entry);
			auto bounds = cell.bounds;
			bounds.expand(lo, hi);

			if (bounds.minimum != cell.bounds.minimum || bounds.maximum != cell.bounds.maximum) {
				cell.bounds = bounds;
				scene.invalidate_occlusion();
				(void)scene.registry().modify<RenderClusterBounds>(cell.cluster,
					[&](auto& current) { current = bounds; });
			}
		}

		slot = {tile, cell.placements.size() - 1};
	} catch (...) {
		if (newModel) {
			models.erase(model);
		}

		throw;
	}

	++model->second.references;
	tiles.add(tile, lo, hi);
	invalidate_placement(lo, hi);
}

void PresentationDoodads::remove(const PresentationMapObjectResource& resource, DoodadSlot slot, MapVisibility& tiles,
	RenderScene& scene) {
	auto it = models.find(&resource);

	if (it == models.end()) {
		return;
	}

	scene.invalidate_occlusion();
	auto tile = cells.find(slot.tile);
	auto cell = tile->second.find(&it->second);
	auto& placements = cell->second.placements;
	dirty = dirty || placements[slot.index].visiblePass == visibilityPass;
	placements[slot.index] = placements.back();
	placements[slot.index].slot->index = slot.index;
	placements.pop_back();

	if (placements.empty()) {
		scene.registry().destroy(cell->second.cluster);
		tile->second.erase(cell);

		if (tile->second.empty()) {
			cells.erase(tile);
		}
	}

	tiles.remove(slot.tile);

	if (--it->second.references == 0) {
		models.erase(it);
	}
}

void PresentationDoodads::invalidate_placement(Vector3 minimum, Vector3 maximum) noexcept {
	if (!dirty && lastView) {
		const float padding = MapVisibility::camera_padding(minimum, maximum, lastCamera.position);
		dirty = lastView->intersects(minimum, maximum, Frustum::AllPlanes, padding);
	}
}

void PresentationDoodads::update(RenderInstanceGroups& output, const MapVisibility& tiles, const Camera& camera,
	int width, int height, const ClusterOcclusion& occlusion) {
	const auto& a = camera.orientation;
	const auto& b = lastCamera.orientation;
	const float rotation = std::abs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w);
	const float dx = camera.position.x - lastCamera.position.x, dy = camera.position.y - lastCamera.position.y,
				dz = camera.position.z - lastCamera.position.z;

	if (!dirty && occlusionVersion == occlusion.version() && width == lastWidth && height == lastHeight &&
		camera.verticalFieldOfView == lastCamera.verticalFieldOfView && camera.nearPlane == lastCamera.nearPlane &&
		camera.farPlane == lastCamera.farPlane &&
		dx * dx + dy * dy + dz * dz <= MapVisibility::CameraTravel * MapVisibility::CameraTravel &&
		rotation >= std::cos(MapVisibility::CameraAngle * 0.5F)) {
		return;
	}

	dirty = true;
	occlusionVersion = occlusion.version();
	++visibilityPass;
	visibleModels.clear();
	const float slope = std::tan(camera.verticalFieldOfView * 0.5F);
	output.transforms.clear();
	output.opaque.clear();
	output.blended.clear();
	transparent.clear();
	const auto forward = camera.forward();
	const float pixelAngle = 2.0F * slope / static_cast<float>(height);
	const auto& view = tiles.frustum();
#ifdef NORTHREND_GPU_PROFILING
	std::size_t candidates = 0, hiddenCells = 0;
	std::array<std::size_t, MapObjectGeometry::DoodadLevels> visibleCounts {};
#endif

	for (const auto tile : tiles.visible_tiles()) {
		const auto found = cells.find(tile);

		if (found == cells.end()) {
			continue;
		}

		const auto tilePlanes = tiles.planes(tile);

		for (auto& [model, cell] : found->second) {
			const float padding = MapVisibility::camera_padding(cell.bounds.minimum, cell.bounds.maximum,
				camera.position);
			const auto mask = view.intersecting_planes(cell.bounds.minimum, cell.bounds.maximum, padding, tilePlanes);

			if (mask == Frustum::Outside) {
				continue;
			}

			if (!occlusion.empty() && occlusion.contains(cell.cluster.id())) {
#ifdef NORTHREND_GPU_PROFILING
				++hiddenCells;
#endif
				continue;
			}

			if (model->visibilityPass != visibilityPass) {
				model->visibilityPass = visibilityPass;
				model->distant.clear();

				for (auto& list : model->visible) {
					list.clear();
				}

				visibleModels.push_back(model);
			}

#ifdef NORTHREND_GPU_PROFILING
			candidates += cell.placements.size();
#endif

			for (auto& p : cell.placements) {
				if (mask && !view.intersects(p.minimum, p.maximum, mask, padding)) {
					continue;
				}

				p.visiblePass = visibilityPass;
				const float depth = (p.center.x - camera.position.x) * forward.x +
					(p.center.y - camera.position.y) * forward.y + (p.center.z - camera.position.z) * forward.z;

				if (model->fixedDetail) {
					model->visible[0].push_back({&p, depth});
					continue;
				}

				const float pixel = std::max(0.0F, depth - p.diameter * 0.5F - padding) * pixelAngle;
				const bool distant = model->impostor.mesh && p.lodExtent * model->sphereScale < pixel * 14.0F;

				if (distant) {
					model->distant.push_back(&p);

					if (model->blended.empty()) {
						continue;
					}
				}

				// Allow a 20% margin when retaining a coarser mesh to avoid toggling at the boundary.
				const auto previous = p.level;
				p.level = 0;

				for (std::size_t level = model->detailPixels.size(); level > 0; --level) {
					const float threshold = pixel * model->detailPixels[level - 1] * (previous >= level ? 1.2F : 1.0F);

					if (p.lodExtent < threshold) {
						p.level = static_cast<std::uint8_t>(level);
						break;
					}
				}

				if (distant) {
					transparent.push_back({depth, &p, model, p.level});
				} else {
					model->visible[p.level].push_back({&p, depth});
				}
			}
		}
	}

	for (const auto* model : visibleModels) {
		if (!model->distant.empty()) {
			auto draw = model->impostor;

			if (model->distant.size() > std::numeric_limits<std::uint32_t>::max() - output.transforms.size()) {
				throw std::overflow_error("M2 impostor count exceeds draw range");
			}

			draw.first = static_cast<std::uint32_t>(output.transforms.size());
			draw.count = static_cast<std::uint32_t>(model->distant.size());

			for (const auto* placement : model->distant) {
				output.transforms.push_back(placement->transform);
			}

			output.opaque.push_back(draw);
#ifdef NORTHREND_GPU_PROFILING
			visibleCounts.back() += model->distant.size();
#endif
		}

		for (std::uint8_t lod = 0; lod < model->visible.size(); ++lod) {
			auto& list = model->visible[lod];

			if (list.empty()) {
				continue;
			}

#ifdef NORTHREND_GPU_PROFILING
			visibleCounts[lod] += list.size();
#endif
			const auto first = output.transforms.size();

			if (list.size() > std::numeric_limits<std::uint32_t>::max() - first) {
				throw std::overflow_error("M2 instance count exceeds draw range");
			}

			for (const auto& entry : list) {
				if (!model->blended.empty()) {
					transparent.push_back({entry.depth, entry.placement, model, lod});
				}

				if (!model->opaque.empty()) {
					output.transforms.push_back(entry.placement->transform);
				}
			}

			for (auto draw : model->opaque) {
				draw.first = static_cast<std::uint32_t>(first);
				draw.count = static_cast<std::uint32_t>(list.size());
				draw.level = lod;
				output.opaque.push_back(draw);
			}
		}
	}

	std::ranges::sort(output.opaque, {}, [](const InstancedSection& draw) {
		return std::tuple {draw.pipelineKey, draw.material, draw.mesh, draw.section, draw.level};
	});
	build_blended(output, camera, slope, static_cast<float>(width) / height);
	lastWidth = width;
	lastHeight = height;
	lastCamera = camera;
	lastView = view;
	dirty = false;
	++output.revision;
#ifdef NORTHREND_GPU_PROFILING
	static Interval interval;

	if (interval.elapsed()) {
		Log::info("M2 visibility: candidate_tiles=", tiles.visible_tiles().size(), " candidate_placements=", candidates,
			" lod0=", visibleCounts[0], " lod1=", visibleCounts[1], " lod2=", visibleCounts[2],
			" lod3=", visibleCounts[3], " occluded_cells=", hiddenCells);
	}
#endif
}

void PresentationDoodads::build_blended(RenderInstanceGroups& output, const Camera& camera, const float slope,
	const float aspect) {
	std::ranges::sort(transparent, [](const Transparent& a, const Transparent& b) { return a.depth > b.depth; });

	if (transparent.empty()) {
		return;
	}

	// Project rays onto one plane through the middle of the visible depth range. Rotating
	// the view cannot change which objects share a ray. Translating its origin by T
	// moves the equivalent point in the old view by T * (depth - plane) / (plane - T.z).
	// Inflate each box by a bound on that displacement throughout the camera cache.
	const float travel = MapVisibility::CameraTravel;
	const float plane = std::max(2.0F * travel, transparent[transparent.size() / 2].depth);
	// One edge per distinct predecessor is sufficient even when two boxes cover many tiles.
	constexpr int columns = 96, rows = 54;
	std::array<std::size_t, columns * rows> lastObject;
	lastObject.fill(NoNode);
	blendNodes.assign(transparent.size(), BlendNode {});
	blendEdges.clear();
	const auto right = camera.right(), up = camera.up(), forward = camera.forward();

	for (std::size_t index = 0; index < transparent.size(); ++index) {
		const auto& item = transparent[index];
		const auto& p = *item.placement;
		const Vector3 delta {
			p.center.x - camera.position.x, p.center.y - camera.position.y, p.center.z - camera.position.z
		};
		const float cx = right.x * delta.x + right.y * delta.y + right.z * delta.z;
		const float cy = up.x * delta.x + up.y * delta.y + up.z * delta.z;
		const float padding = travel * (std::abs(item.depth - plane) + 0.5F * p.diameter) / (plane - travel);
		int left = 0, bottom = 0, top = rows - 1, last = columns - 1;
		const auto projectedExtent = [&](Vector3 axis) {
			return padding +
				0.5F *
				(std::abs(axis.x) * (p.maximum.x - p.minimum.x) + std::abs(axis.y) * (p.maximum.y - p.minimum.y) +
					std::abs(axis.z) * (p.maximum.z - p.minimum.z));
		};
		const float depthExtent = projectedExtent(forward);

		if (item.depth > depthExtent + camera.nearPlane) {
			const float nearScale = 1.0F / ((item.depth - depthExtent) * slope);
			const float farScale = 1.0F / ((item.depth + depthExtent) * slope);
			const auto tile = [](float coordinate, int count) {
				return std::clamp(static_cast<int>((std::clamp(coordinate, -1.0F, 1.0F) * 0.5F + 0.5F) * count), 0,
					count - 1);
			};
			const float halfWidth = projectedExtent(right), halfHeight = projectedExtent(up);
			const float x0 = (cx - halfWidth) / aspect, x1 = (cx + halfWidth) / aspect;
			const float y0 = cy - halfHeight, y1 = cy + halfHeight;
			left = tile(std::min(x0 * nearScale, x0 * farScale), columns);
			last = tile(std::max(x1 * nearScale, x1 * farScale), columns);
			bottom = tile(std::min(y0 * nearScale, y0 * farScale), rows);
			top = tile(std::max(y1 * nearScale, y1 * farScale), rows);
		}

		for (int y = bottom; y <= top; ++y) {
			for (auto& lastIndex : std::span(lastObject).subspan(y * columns + left, last - left + 1)) {
				const auto previous = std::exchange(lastIndex, index);

				if (previous == NoNode || blendNodes[previous].lastSuccessor == index) {
					continue;
				}

				auto& predecessor = blendNodes[previous];
				predecessor.lastSuccessor = index;
				blendEdges.push_back({index, predecessor.firstEdge});
				predecessor.firstEdge = blendEdges.size() - 1;
				++blendNodes[index].dependencies;
			}
		}
	}

	std::size_t groupCount = 0;

	for (auto* model : visibleModels) {
		if (!model->blended.empty()) {
			model->blendGroup = groupCount;
			groupCount += model->visible.size();
		}
	}

	readyInstances.resize(groupCount);

	for (auto& ready : readyInstances) {
		ready.clear();
	}

	readyGroups.clear();
	const auto makeReady = [&](std::size_t index) {
		const auto& item = transparent[index];
		const auto group = item.model->blendGroup + item.level;
		auto& ready = readyInstances[group];

		if (ready.empty()) {
			readyGroups.push_back(group);
		}

		ready.push_back(index);
	};

	for (std::size_t i = 0; i < blendNodes.size(); ++i) {
		if (blendNodes[i].dependencies == 0) {
			makeReady(i);
		}
	}

	if (transparent.size() > std::numeric_limits<std::uint32_t>::max() - output.transforms.size()) {
		throw std::overflow_error("M2 instance count exceeds draw range");
	}

	for (std::size_t g = 0; g < readyGroups.size(); ++g) {
		const auto group = readyGroups[g];
		auto& ready = readyInstances[group];
		const auto& item = transparent[ready.front()];
		const auto first = static_cast<std::uint32_t>(output.transforms.size());
		// In a multi-pass draw all instances complete pass one before pass two.
		// Only mutually independent objects may enter that batch together.
		const auto limit = item.model->blended.size() == 1 ? NoNode : ready.size();
		std::size_t count = 0;

		while (count < ready.size() && count < limit) {
			const auto i = ready[count++];
			output.transforms.push_back(transparent[i].placement->transform);

			for (auto edge = blendNodes[i].firstEdge; edge != NoNode; edge = blendEdges[edge].next) {
				const auto next = blendEdges[edge].successor;

				if (--blendNodes[next].dependencies == 0) {
					makeReady(next);
				}
			}
		}

		for (auto draw : item.model->blended) {
			draw.first = first;
			draw.level = item.level;
			draw.count = static_cast<std::uint32_t>(count);
			output.blended.push_back(draw);
		}

		ready.erase(ready.begin(), ready.begin() + static_cast<std::ptrdiff_t>(count));

		if (!ready.empty()) {
			readyGroups.push_back(group);
		}
	}
}

}
