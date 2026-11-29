#include "Presentation/Map/Object/doodads.hpp"

#include "Presentation/Map/visibility.hpp"
#include "Presentation/Map/Object/instance.hpp"
#include "Presentation/Map/Object/resource.hpp"
#include "World/Map/Object/asset.hpp"

#ifdef NORTHREND_GPU_PROFILING
#include "Debug/interval.hpp"
#include "Debug/log.hpp"
#endif

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <tuple>

namespace Northrend {

namespace {

Vector3 minimum(Vector3 a, Vector3 b) {
	return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)};
}

Vector3 maximum(Vector3 a, Vector3 b) {
	return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)};
}
}

PresentationDoodads::Model::Model(const PresentationMapObjectResource& resource) {
	const auto& asset = *resource.model();
	const auto& geometry = asset.geometry();
	for (std::size_t i = 0; i < this->detailPixels.size(); ++i) {
		// Even an exactly planar simplification keeps its original mesh for close views.
		this->detailPixels[i] = 1.25F / std::max(geometry.detail_errors()[i], i ? 0.0125F : 0.005F);
	}
	for (const auto& section : geometry.sections()) {
		const auto material = resource.material(section.material);
		if (!material) {
			continue;
		}
		const auto& properties = asset.materials()[section.material];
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
	std::size_t tile, DoodadSlot& slot, MapVisibility& tiles) {
	const auto& geometry = resource.model()->geometry();
	if (!resource.mesh() || geometry.clusters().empty()) {
		return;
	}
	const auto transform = PresentationMapObjectInstance::transform(placement);
	const auto& bounds = geometry.clusters().front();
	const auto [lo, hi] = PresentationMapObjectInstance::transform_bounds(transform, bounds.minimum, bounds.maximum);
	const float x = hi.x - lo.x, y = hi.y - lo.y, z = hi.z - lo.z;
	const Vector3 center {lo.x + x * 0.5F, lo.y + y * 0.5F, lo.z + z * 0.5F};
	const Placement entry {lo, hi, center, std::sqrt(x * x + y * y + z * z), transform, &slot};

	auto [model, newModel] = models.try_emplace(&resource, resource);
	try {
		auto& tileCells = cells[tile];
		auto [group, inserted] = tileCells.try_emplace(&model->second, entry);
		auto& cell = group->second;
		if (!inserted) {
			cell.placements.push_back(entry);
			cell.minimum = minimum(lo, cell.minimum);
			cell.maximum = maximum(hi, cell.maximum);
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
	dirty = true;
}

void PresentationDoodads::remove(const PresentationMapObjectResource& resource, DoodadSlot slot, MapVisibility& tiles) {
	auto it = models.find(&resource);
	if (it == models.end()) {
		return;
	}
	dirty = true;
	auto tile = cells.find(slot.tile);
	auto cell = tile->second.find(&it->second);
	auto& placements = cell->second.placements;
	placements[slot.index] = placements.back();
	placements[slot.index].slot->index = slot.index;
	placements.pop_back();
	if (placements.empty()) {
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

void PresentationDoodads::update(RenderInstanceGroups& output, const MapVisibility& tiles, const Camera& camera,
	int width, int height) {
	const auto& a = camera.orientation;
	const auto& b = lastCamera.orientation;
	const float rotation = std::abs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w);
	const float dx = camera.position.x - lastCamera.position.x, dy = camera.position.y - lastCamera.position.y,
				dz = camera.position.z - lastCamera.position.z;
	if (!dirty && width == lastWidth && height == lastHeight &&
		camera.verticalFieldOfView == lastCamera.verticalFieldOfView && camera.nearPlane == lastCamera.nearPlane &&
		camera.farPlane == lastCamera.farPlane &&
		dx * dx + dy * dy + dz * dz <= MapVisibility::CameraTravel * MapVisibility::CameraTravel &&
		rotation >= std::cos(MapVisibility::CameraAngle * 0.5F)) {
		return;
	}
	dirty = true;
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
	std::size_t candidates = 0;
	std::array<std::size_t, MapObjectGeometry::DoodadLevels> visibleCounts {};
#endif
	for (const auto tile : tiles.visible_tiles()) {
		const auto found = cells.find(tile);
		if (found == cells.end()) {
			continue;
		}
		const auto tilePlanes = tiles.planes(tile);
		for (const auto& [model, cell] : found->second) {
			const float padding = MapVisibility::camera_padding(cell.minimum, cell.maximum, camera.position);
			const auto mask = view.intersecting_planes(cell.minimum, cell.maximum, padding, tilePlanes);
			if (mask == Frustum::Outside) {
				continue;
			}
			if (model->visibilityPass != visibilityPass) {
				model->visibilityPass = visibilityPass;
				for (auto& list : model->visible) {
					list.clear();
				}
				visibleModels.push_back(model);
			}
#ifdef NORTHREND_GPU_PROFILING
			candidates += cell.placements.size();
#endif
			for (const auto& p : cell.placements) {
				if (mask && !view.intersects(p.minimum, p.maximum, mask, padding)) {
					continue;
				}
				const float depth = (p.center.x - camera.position.x) * forward.x +
					(p.center.y - camera.position.y) * forward.y + (p.center.z - camera.position.z) * forward.z;
				const float pixel = std::max(0.0F, depth - p.diameter * 0.5F - padding) * pixelAngle;
				if (p.diameter < pixel * 0.5F) {
					continue;
				}
				// Limit the projected simplification error to roughly one pixel.
				std::size_t level = 0;
				if (p.diameter < pixel * model->detailPixels[1]) {
					level = 2;
				} else if (p.diameter < pixel * model->detailPixels[0]) {
					level = 1;
				}
				model->visible[level].push_back({&p, depth});
			}
		}
	}
	for (const auto* model : visibleModels) {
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
					transparent.push_back({entry.depth, entry.placement, 0, model, lod});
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
	dirty = false;
	++output.revision;
#ifdef NORTHREND_GPU_PROFILING
	static Interval interval;
	if (interval.elapsed()) {
		Log::info("M2 visibility: candidate_tiles=", tiles.visible_tiles().size(), " candidate_placements=", candidates,
			" lod0=", visibleCounts[0], " lod1=", visibleCounts[1], " lod2=", visibleCounts[2]);
	}
#endif
}

void PresentationDoodads::build_blended(RenderInstanceGroups& output, const Camera& camera, const float slope,
	const float aspect) {
	std::ranges::sort(transparent, [](const Transparent& a, const Transparent& b) { return a.depth > b.depth; });
	// Batches in one layer occupy disjoint screen tiles. Overlapping translucent
	// objects retain their back-to-front order, including multi-pass materials.
	constexpr int columns = 64, rows = 36;
	std::array<std::uint32_t, columns * rows> layers {};
	const auto right = camera.right(), up = camera.up();
	for (auto& item : transparent) {
		const auto& p = *item.placement;
		const Vector3 delta {
			p.center.x - camera.position.x, p.center.y - camera.position.y, p.center.z - camera.position.z
		};
		const float cx = right.x * delta.x + right.y * delta.y + right.z * delta.z;
		const float cy = up.x * delta.x + up.y * delta.y + up.z * delta.z;
		const float radius = p.diameter * 0.5F + MapVisibility::CameraTravel +
			MapVisibility::CameraAngle * (std::abs(cx) + std::abs(cy) + std::abs(item.depth) + p.diameter);
		int left = 0, bottom = 0, top = rows - 1, last = columns - 1;
		if (item.depth > radius + camera.nearPlane) {
			const float nearScale = 1.0F / ((item.depth - radius) * slope);
			const float farScale = 1.0F / ((item.depth + radius) * slope);
			const auto tile = [](float coordinate, int count) {
				return std::clamp(static_cast<int>((std::clamp(coordinate, -1.0F, 1.0F) * 0.5F + 0.5F) * count), 0,
					count - 1);
			};
			const float x0 = (cx - radius) / aspect, x1 = (cx + radius) / aspect;
			const float y0 = cy - radius, y1 = cy + radius;
			left = tile(std::min(x0 * nearScale, x0 * farScale), columns);
			last = tile(std::max(x1 * nearScale, x1 * farScale), columns);
			bottom = tile(std::min(y0 * nearScale, y0 * farScale), rows);
			top = tile(std::max(y1 * nearScale, y1 * farScale), rows);
		}
		for (int y = bottom; y <= top; ++y) {
			const auto row = std::span(layers).subspan(y * columns + left, last - left + 1);
			item.layer = std::max(item.layer, *std::ranges::max_element(row));
		}
		for (int y = bottom; y <= top; ++y) {
			std::fill_n(layers.begin() + y * columns + left, last - left + 1, item.layer + 1);
		}
	}
	std::ranges::sort(transparent, {}, [](const Transparent& item) {
		return std::tuple {
			item.layer, item.model->blended.front().pipelineKey, item.model->blended.front().material,
			item.model->blended.front().mesh, item.level
		};
	});
	for (std::size_t i = 0; i < transparent.size();) {
		const auto& item = transparent[i];
		const auto first = output.transforms.size();
		do {
			output.transforms.push_back(transparent[i++].placement->transform);
		} while (i < transparent.size() && transparent[i].layer == item.layer && transparent[i].model == item.model &&
			transparent[i].level == item.level);
		if (output.transforms.size() > std::numeric_limits<std::uint32_t>::max()) {
			throw std::overflow_error("M2 instance count exceeds draw range");
		}
		for (auto draw : item.model->blended) {
			draw.first = static_cast<std::uint32_t>(first);
			draw.level = item.level;
			draw.count = static_cast<std::uint32_t>(output.transforms.size() - first);
			output.blended.push_back(draw);
		}
	}
}

}
