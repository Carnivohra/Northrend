#pragma once

#include "Asset/Format/M2/animation.hpp"

namespace Northrend {

class MapObjectEffects final {
public:
	explicit MapObjectEffects(const M2Animation& clip);
	[[nodiscard]] std::uint32_t skin() const noexcept {
		return skinOffset;
	}
	[[nodiscard]] auto data() const noexcept {
		return std::as_bytes(std::span(rows));
	}
	[[nodiscard]] std::span<const std::byte> sample(const M2Animation& clip, std::uint64_t time);

private:
	std::vector<M2Animation::Row> rows;
	std::vector<Matrix4> bones;
	std::size_t dynamicRows = 0;
	std::uint32_t skinOffset = 0;
};

}
