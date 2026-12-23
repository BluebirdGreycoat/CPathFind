#pragma once

#include <string>

namespace cpp {

// Job abort string for bad nodenames or oversize AABB (stats.error).
constexpr std::string_view kApiMisuse = "API misuse";

} // namespace cpp
