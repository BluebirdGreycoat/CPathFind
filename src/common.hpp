#pragma once

#include <string>
#include <cstdint>
#include <cstddef>

namespace cpp {

// Signed axis type for WorldPos and BlockPos. Matches engine v3s16
// today; change this if the engine widens map coordinates.
using MapInt = std::int16_t;

// Job abort string for bad nodenames or oversize AABB (stats.error).
constexpr std::string_view kApiMisuse = "API misuse";

// Engine CONTENT_AIR (mapnode.h). Reserved CID, not cid_of("air").
constexpr std::uint16_t kContentAir = 126;

// Inclusive AABB voxel cap, same as engine MAX_WORKING_VOLUME.
constexpr std::uint64_t kMaxWorkingVolume = 150000000ULL;

} // namespace cpp
