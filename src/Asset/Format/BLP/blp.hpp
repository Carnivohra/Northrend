#pragma once

#include "Render/Texture/data.hpp"

#include <memory>

namespace Northrend {

class AssetData;

class Blp final {
public:
	static constexpr std::size_t MaximumMipCount = 16;

	explicit Blp(std::shared_ptr<const AssetData> data);

	// The mip bytes belong to this BLP.
	[[nodiscard]] const TextureData& texture() const& noexcept;
	const TextureData& texture() const&& = delete;

private:
	struct Image {
		TextureData texture;
		std::shared_ptr<const AssetData> storage;
	};

	[[nodiscard]] static Image decode(std::shared_ptr<const AssetData> data);
	[[nodiscard]] static Image decode_version2(std::shared_ptr<const AssetData> data);

	Image image;
};

}
