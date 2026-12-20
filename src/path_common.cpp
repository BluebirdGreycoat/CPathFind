// Shared algorithm implementation functions.

#include "path_common.hpp"
#include "map_view.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace cpp {
namespace detail {

bool valid_walkable(const PathOpts& opts, const NodeInfo& cell)
{
	if (cell.flags.avoid()) {
		return false;
	}
	if (cell.flags.trapdoor() || cell.flags.door()) {
		// If later we wanted to allow walking on a horizontal closed trapdoor,
		// that would require some special-casing code.
		return false;
	}
	if (cell.flags.walkable() && opts.dangerous_paths) {
		return true;
	}
	if (cell.flags.walkable() && !cell.flags.liquid() && !cell.flags.hurt()) {
		return true;
	}
	return false;
}

bool valid_bodycell(const PathOpts& opts, const NodeInfo& cell)
{
	if (cell.flags.avoid()) {
		return false;
	}
	if (!cell.flags.walkable() && opts.dangerous_paths) {
		return true;
	}
	if (!cell.flags.walkable() && !cell.flags.liquid() && !cell.flags.hurt()) {
		return true;
	}
	if (opts.pass_doors && (cell.flags.door() || cell.flags.trapdoor())) {
		// Valid bodycell if door, trapdoor, or hidden door node.
		return true;
	}
	return false;
}

bool valid_climbcell(const PathOpts& opts, const NodeInfo& cell)
{
	if (cell.flags.avoid()) {
		return false;
	}
	if (cell.flags.climbable() && opts.dangerous_paths) {
		return true;
	}
	if (cell.flags.climbable() && !cell.flags.liquid() && !cell.flags.hurt()) {
		return true;
	}
	return false;
}

bool cell_dangerous(const PathOpts& opts, const NodeInfo& cell)
{
	if (opts.dangerous_paths) {
		return false;
	}
	if (cell.flags.liquid() || cell.flags.hurt()) {
		return true;
	}
	return false;
}

} // namespace detail

namespace heuristic {
namespace {

std::uint32_t axis_abs(std::int16_t a, std::int16_t b)
{
	const std::int32_t d = static_cast<std::int32_t>(a)
		- static_cast<std::int32_t>(b);
	return d < 0 ? static_cast<std::uint32_t>(-d)
		: static_cast<std::uint32_t>(d);
}

std::uint32_t ceil_div(std::uint32_t a, std::uint32_t b)
{
	return b == 0 ? a : (a + b - 1) / b;
}

float h_manhattan(WorldPos a, WorldPos b)
{
	return static_cast<float>(
		axis_abs(a.x, b.x) + axis_abs(a.y, b.y) + axis_abs(a.z, b.z));
}

float h_chebyshev(WorldPos a, WorldPos b)
{
	return static_cast<float>(std::max(axis_abs(a.x, b.x),
		std::max(axis_abs(a.y, b.y), axis_abs(a.z, b.z))));
}

float h_distance(WorldPos a, WorldPos b)
{
	const float dx = static_cast<float>(axis_abs(a.x, b.x));
	const float dy = static_cast<float>(axis_abs(a.y, b.y));
	const float dz = static_cast<float>(axis_abs(a.z, b.z));
	return std::sqrt(dx * dx + dy * dy + dz * dz);
}

bool six_connected(const PathOpts& opts)
{
	if (opts.flying_paths) {
		return !opts.diagonal_paths;
	}
	return !opts.diagonal_paths && opts.max_jump <= 1 && opts.max_drop <= 1;
}

// Fixed: flying 6-dir Manhattan, flying 26-dir Chebyshev, ground
// Chebyshev XZ plus ceil(|dy| / jump-or-drop). Euclidean: flying
// 6-dir Manhattan, otherwise Distance.
float h_auto(WorldPos a, WorldPos b, const PathOpts& opts)
{
	if (opts.step_cost == StepCostKind::Euclidean) {
		if (opts.flying_paths && !opts.diagonal_paths) {
			return h_manhattan(a, b);
		}
		return h_distance(a, b);
	}

	if (opts.flying_paths) {
		if (opts.diagonal_paths) {
			return h_chebyshev(a, b);
		}
		return h_manhattan(a, b);
	}

	const std::uint32_t xz = std::max(axis_abs(a.x, b.x), axis_abs(a.z, b.z));
	const std::int32_t dy = static_cast<std::int32_t>(b.y)
		- static_cast<std::int32_t>(a.y);
	const std::uint32_t ady = dy < 0
		? static_cast<std::uint32_t>(-dy)
		: static_cast<std::uint32_t>(dy);
	std::uint32_t y_h = 0;
	if (dy > 0) {
		y_h = ceil_div(ady, opts.max_jump);
	} else if (dy < 0) {
		y_h = ceil_div(ady, opts.max_drop);
	}
	return std::max(xz, y_h);
}

} // namespace

float edge_cost(WorldPos from, WorldPos to, const PathOpts& opts)
{
	if (opts.step_cost != StepCostKind::Euclidean) {
		return 1.f;
	}
	const float dx = static_cast<float>(from.x) - static_cast<float>(to.x);
	const float dy = static_cast<float>(from.y) - static_cast<float>(to.y);
	const float dz = static_cast<float>(from.z) - static_cast<float>(to.z);
	return std::sqrt(dx * dx + dy * dy + dz * dz);
}

HeuristicKind resolve_heuristic(const PathOpts& opts)
{
	const auto k = opts.heuristic;
	if (k == HeuristicKind::Default) {
		return k;
	}
	if (opts.step_cost == StepCostKind::Euclidean) {
		if (k == HeuristicKind::Manhattan) {
			return six_connected(opts) ? k : HeuristicKind::Default;
		}
		return k;
	}
	if (opts.flying_paths) {
		if (opts.diagonal_paths) {
			return k == HeuristicKind::Chebyshev
				? k : HeuristicKind::Default;
		}
		return k;
	}
	const bool unit_y = opts.max_jump <= 1 && opts.max_drop <= 1;
	if (k == HeuristicKind::Manhattan) {
		return (!opts.diagonal_paths && unit_y)
			? k : HeuristicKind::Default;
	}
	if (k == HeuristicKind::Chebyshev) {
		return unit_y ? k : HeuristicKind::Default;
	}
	return HeuristicKind::Default;
}

float heuristic(WorldPos a, WorldPos b, const PathOpts& opts)
{
	switch (opts.heuristic) {
	case HeuristicKind::Manhattan:
		return h_manhattan(a, b);
	case HeuristicKind::Chebyshev:
		return h_chebyshev(a, b);
	case HeuristicKind::Distance:
		return h_distance(a, b);
	case HeuristicKind::Default:
	default:
		return h_auto(a, b, opts);
	}
}

} // namespace heuristic
} // namespace cpp
