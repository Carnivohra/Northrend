#pragma once

#include <cstdint>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <vector>

namespace Northrend {

template <class Handle> class HandleAllocator {
public:
	[[nodiscard]] Handle allocate() {
		const std::scoped_lock lock(this->access);

		if (!this->availableValues.empty()) {
			const auto value = this->availableValues.back();
			this->availableValues.pop_back();
			return Handle(value);
		}

		if (this->nextValue == std::numeric_limits<std::uint64_t>::max()) {
			throw std::overflow_error("Render handle space is exhausted");
		}

		return Handle(this->nextValue++);
	}

	void release(Handle handle) {
		if (handle) {
			const std::scoped_lock lock(this->access);
			this->availableValues.push_back(handle.id());
		}
	}

protected:
	HandleAllocator() = default;
	~HandleAllocator() = default;

private:
	std::mutex access;
	std::vector<std::uint64_t> availableValues;
	std::uint64_t nextValue = 1;
};

}
