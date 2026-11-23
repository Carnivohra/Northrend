#pragma once

#include "Render/Material/material.hpp"
#include "Render/allocator.hpp"

namespace Northrend {

class MaterialHandleAllocator final : public HandleAllocator<MaterialHandle> {};

}
