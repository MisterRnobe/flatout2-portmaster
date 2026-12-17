#pragma once
#include <array>
#include <cstdint>
#include <vector>

namespace fo2guest {
// Unsorted records owned by the primary view. Empty a bucket after its
// last synchronous pass so later shadow gathers see only pending draws.
using SceneRecord=std::array<uint32_t,4>;
using SceneRecords=std::array<std::vector<SceneRecord>,20>;
}
