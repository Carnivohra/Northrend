#pragma once

#include "Asset/Stream/priority.hpp"
#include "Asset/Stream/request.hpp"
#include "Asset/id.hpp"

#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

namespace Northrend {

class AssetState;
class AssetStore;
class ThreadPool;
class Work;

class AssetStreamer final {
public:
	AssetStreamer(AssetStore& store, ThreadPool& pool) noexcept;
	~AssetStreamer();

	AssetStreamer(const AssetStreamer&) = delete;
	AssetStreamer& operator=(const AssetStreamer&) = delete;
	AssetStreamer(AssetStreamer&&) = delete;
	AssetStreamer& operator=(AssetStreamer&&) = delete;

	[[nodiscard]] AssetRequest request(AssetId asset, AssetPriority priority = AssetPriority::normal);

	void tick() noexcept;
	void stop() noexcept;

private:
	void load(const std::shared_ptr<AssetState>& state) noexcept;

	struct Entry final {
		std::weak_ptr<AssetState> state;
		std::shared_ptr<Work> work;
	};

	AssetStore& store;
	ThreadPool& pool;
	std::mutex mutex;
	std::unordered_map<std::string, Entry> active;
	std::chrono::steady_clock::time_point nextPrune {};
	bool stopping = false;
};

}
