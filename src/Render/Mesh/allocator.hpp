#pragma once

#include "Render/Mesh/mesh.hpp"
#include "Render/allocator.hpp"

namespace Northrend {

class MeshHandleAllocator final : public HandleAllocator<MeshHandle> {};

}
