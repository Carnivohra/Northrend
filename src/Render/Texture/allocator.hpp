#pragma once

#include "Render/Texture/texture.hpp"
#include "Render/allocator.hpp"

namespace Northrend {

class TextureHandleAllocator final : public HandleAllocator<TextureHandle> {};

}
