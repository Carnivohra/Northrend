#include "World/Map/Tile/grid.hpp"

#include "World/Map/layout.hpp"
#include "World/Map/Tile/focus.hpp"
#include "World/Map/Tile/result.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <span>
#include <utility>

namespace Northrend {

TileGrid::TileGrid(const std::uint32_t generation, std::shared_ptr<const MapLayout> layout) noexcept :
	mapLayout(std::move(layout)), currentGeneration(generation == 0 ? 1 : generation) {}

std::vector<std::pair<std::size_t, std::size_t>> TileGrid::focus(const TileFocus& focus) {
	std::vector<std::pair<std::size_t, std::size_t>> released;
	this->requestPosition = 0;
	this->requestCount = 0;
	const int focusX = static_cast<int>(focus.x());
	const int focusY = static_cast<int>(focus.y());
	const int radius = static_cast<int>(focus.radius());
	const bool active = focus.active() && this->mapLayout;

	for (std::size_t y = 0; y < Size; ++y) {
		const int dy = static_cast<int>(y) - focusY;

		for (std::size_t x = 0; x < Size; ++x) {
			const auto tile = index(x, y);
			auto& state = this->states[tile];
			const int dx = static_cast<int>(x) - focusX;
			const int squaredDistance = dx * dx + dy * dy;

			if (active && squaredDistance <= radius * radius && this->mapLayout->has_tile(x, y)) {
				if (state == TileState::missing || state == TileState::requested || state == TileState::failed) {
					const auto distance = static_cast<std::uint8_t>(std::ceil(std::sqrt(squaredDistance)));
					this->requests[this->requestCount++] = {distance, tile};
					state = TileState::requested;
				}

				continue;
			}

			if (state == TileState::ready || state == TileState::active) {
				this->tiles[tile].reset();
				released.emplace_back(x, y);
			}

			state = TileState::missing;
		}
	}

	std::ranges::sort(std::span(this->requests).first(this->requestCount));

	return released;
}

std::optional<TileRequest> TileGrid::next_request() noexcept {
	while (this->requestPosition < this->requestCount) {
		const auto [distance, tile] = this->requests[this->requestPosition++];

		if (this->states[tile] != TileState::requested) {
			continue;
		}

		this->states[tile] = TileState::loading;
		return TileRequest(tile, distance, this->currentGeneration, this->mapLayout->high_resolution_alpha());
	}

	return std::nullopt;
}

bool TileGrid::defer(const TileRequest& request) noexcept {
	if (request.generation() != this->currentGeneration || this->requestPosition == 0) {
		return false;
	}

	const std::uint16_t tile = index(request.x(), request.y());

	if (this->states[tile] != TileState::loading || this->requests[this->requestPosition - 1].tile != tile) {
		return false;
	}

	--this->requestPosition;
	this->states[tile] = TileState::requested;
	return true;
}

bool TileGrid::complete(TileResult result) noexcept {
	const TileRequest& request = result.request();
	const std::uint16_t tile = index(request.x(), request.y());

	if (request.generation() != this->currentGeneration || this->states[tile] != TileState::loading) {
		return false;
	}

	if (!result.succeeded()) {
		this->states[tile] = TileState::failed;
		return true;
	}

	this->tiles[tile] = std::move(result).data();
	this->states[tile] = TileState::ready;
	return true;
}

bool TileGrid::fail(const TileRequest& request) noexcept {
	const std::uint16_t tile = index(request.x(), request.y());

	if (request.generation() != this->currentGeneration || this->states[tile] != TileState::loading) {
		return false;
	}

	this->states[tile] = TileState::failed;
	return true;
}

bool TileGrid::activate(const std::size_t x, const std::size_t y) noexcept {
	if (x >= Size || y >= Size) {
		return false;
	}

	TileState& state = this->states[index(x, y)];

	if (state == TileState::active) {
		return true;
	}

	if (state != TileState::ready) {
		return false;
	}

	state = TileState::active;
	return true;
}

bool TileGrid::deactivate(const std::size_t x, const std::size_t y) noexcept {
	if (x >= Size || y >= Size) {
		return false;
	}

	TileState& state = this->states[index(x, y)];

	if (state != TileState::active) {
		return false;
	}

	state = TileState::ready;
	return true;
}

void TileGrid::release(const std::size_t x, const std::size_t y) noexcept {
	if (x < Size && y < Size) {
		const std::uint16_t tile = index(x, y);
		this->tiles[tile].reset();
		this->states[tile] = TileState::missing;
	}
}

void TileGrid::reset() noexcept {
	this->states.fill(TileState::missing);
	this->tiles.fill(nullptr);
	this->requestPosition = 0;
	this->requestCount = 0;

	if (this->currentGeneration == std::numeric_limits<std::uint32_t>::max()) {
		this->currentGeneration = 1;
	} else {
		++this->currentGeneration;
	}
}

TileState TileGrid::state(const std::size_t x, const std::size_t y) const noexcept {
	return x < Size && y < Size ? this->states[index(x, y)] : TileState::missing;
}

const MapTile* TileGrid::tile(const std::size_t x, const std::size_t y) const noexcept {
	return x < Size && y < Size ? this->tiles[index(x, y)].get() : nullptr;
}

const std::optional<Vector3>& TileGrid::center() const noexcept {
	return this->mapLayout->center();
}

std::size_t TileGrid::pending() const noexcept {
	std::size_t count = 0;

	for (std::size_t position = this->requestPosition; position < this->requestCount; ++position) {
		count += this->states[this->requests[position].tile] == TileState::requested;
	}

	return count;
}

std::uint32_t TileGrid::generation() const noexcept {
	return this->currentGeneration;
}

}
