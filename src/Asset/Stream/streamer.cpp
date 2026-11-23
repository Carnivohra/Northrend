#include "Asset/Stream/streamer.hpp"

#include "Asset/Stream/state.hpp"
#include "Asset/store.hpp"
#include "Thread/pool.hpp"

#include <exception>
#include <stdexcept>
#include <utility>

namespace Northrend {

AssetStreamer::AssetStreamer(AssetStore& store, ThreadPool& pool) noexcept : store(store), pool(pool) {}

AssetStreamer::~AssetStreamer() {
	this->stop();
}

AssetRequest AssetStreamer::request(AssetId asset, AssetPriority priority) {
	std::string key(asset.path());
	const std::scoped_lock lock(this->mutex);

	if (this->stopping) {
		throw std::runtime_error("Asset streamer is stopped");
	}

	auto position = this->active.try_emplace(std::move(key)).first;
	Entry& entry = position->second;

	if (auto state = entry.state.lock()) {
		if (state->queued() && priority > state->priority() && this->pool.promote(entry.work, priority)) {
			state->set_priority(priority);
		}

		return AssetRequest(std::move(state));
	}

	try {
		auto state = std::make_shared<AssetState>(std::move(asset), priority);
		entry.work = this->pool.submit(priority, [this, state] { this->load(state); });
		entry.state = state;
		return AssetRequest(std::move(state));
	} catch (...) {
		this->active.erase(position);
		throw;
	}
}

void AssetStreamer::tick() noexcept {
	const std::scoped_lock lock(this->mutex);
	const auto now = std::chrono::steady_clock::now();

	if (now >= this->nextPrune) {
		std::erase_if(this->active,
			[](const auto& pair) { return pair.second.state.expired() && pair.second.work->ready(); });
		this->nextPrune = now + std::chrono::milliseconds(100);
	}
}

void AssetStreamer::stop() noexcept {
	decltype(this->active) pending;
	{
		const std::scoped_lock lock(this->mutex);

		if (this->stopping) {
			return;
		}

		this->stopping = true;
		pending.swap(this->active);
	}

	for (auto& [key, entry] : pending) {
		if (auto state = entry.state.lock()) {
			state->cancel();
		}

		entry.work->cancel();
	}

	for (auto& [key, entry] : pending) {
		try {
			entry.work->wait();
		} catch (...) {
		}
	}
}

void AssetStreamer::load(const std::shared_ptr<AssetState>& state) noexcept {
	if (!state->begin()) {
		return;
	}

	try {
		auto data = std::make_shared<AssetData>(this->store.read(state->asset()));
		state->complete(std::move(data));
	} catch (...) {
		state->fail(std::current_exception());
	}
}

}
