#pragma once

// Common functions shared between pathfinder algorithms.

#include "map_view.hpp"
#include "path_opts.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <type_traits>

namespace cpp {
namespace detail {

// Cell classification primitives.
bool valid_walkable(const PathOpts& opts, const NodeInfo& cell);
bool valid_bodycell(const PathOpts& opts, const NodeInfo& cell);
bool valid_climbcell(const PathOpts& opts, const NodeInfo& cell);
bool cell_dangerous(const PathOpts& opts, const NodeInfo& cell);

template<typename Lookup>
std::optional<bool> valid_footspace(const PathOpts& opts, WorldPos pos,
	Lookup&& lookup)
{
#pragma GCC diagnostic ignored "-Wnarrowing"
	bool min_1_walkable = false;
	bool max_0_dangerous = true;
	for (std::uint16_t z = 0; z < opts.path_xz; ++z) {
		for (std::uint16_t x = 0; x < opts.path_xz; ++x) {
			const WorldPos foot {
				pos.x + x,
				pos.y - 1,
				pos.z + z
			};
			const auto cell = lookup(foot);
			if (!cell) {
				return std::nullopt;
			}
			if (valid_walkable(opts, *cell)) {
				min_1_walkable = true;
			}
			if (cell_dangerous(opts, *cell)) {
				max_0_dangerous = false;
			}
		}
	}
	return min_1_walkable && max_0_dangerous;
#pragma GCC diagnostic pop
}

// Bottom XZ plane of the body prism (h = 0) is all climbable. Footspace
// has no dangerous cells (air is OK: hanging ladder).
template<typename Lookup>
std::optional<bool> valid_climbspace(const PathOpts& opts, WorldPos pos,
	Lookup&& lookup)
{
#pragma GCC diagnostic ignored "-Wnarrowing"
	if (!opts.enable_climbing) { return false; }

	for (std::uint16_t z = 0; z < opts.path_xz; ++z) {
		for (std::uint16_t x = 0; x < opts.path_xz; ++x) {
			const WorldPos foot {
				pos.x + x,
				pos.y - 1,
				pos.z + z
			};
			const WorldPos bottom {
				pos.x + x,
				pos.y,
				pos.z + z
			};
			const auto fcell = lookup(foot);
			const auto bcell = lookup(bottom);
			if (!fcell || !bcell) { return std::nullopt; }
			if (cell_dangerous(opts, *fcell)) { return false; }
			if (!valid_climbcell(opts, *bcell)) { return false; }
		}
	}

	return true;
#pragma GCC diagnostic pop
}

// True if body cells at pos+(0,h,0) for h in [0, path_height) all pass
// valid_bodycell. Empty means a lookup missed (need-data); false means a
// body cell failed. lookup(WorldPos) -> optional<NodeInfo>.
template<typename Lookup>
std::optional<bool> valid_bodyspace(
	const PathOpts& opts, WorldPos pos, Lookup&& lookup)
{
#pragma GCC diagnostic ignored "-Wnarrowing"
	// Iterate X-fastest.
	for (std::uint16_t z = 0; z < opts.path_xz; ++z) {
		for (std::uint16_t h = 0; h < opts.path_height; ++h) {
			for (std::uint16_t x = 0; x < opts.path_xz; ++x) {
				const WorldPos body {
					pos.x + x,
					pos.y + h,
					pos.z + z
				};
				const auto cell = lookup(body);
				if (!cell) { return std::nullopt; }
				if (!valid_bodycell(opts, *cell)) { return false; }
			}
		}
	}
	return true;
#pragma GCC diagnostic pop
}

// True if every body cell at pos+(x,h,z) has cid corner_entry.
// Empty means a lookup missed (need-data); false means a cell forbids
// a corner cut (doors). lookup(WorldPos) -> optional<NodeInfo>.
template<typename Lookup>
std::optional<bool> valid_corner_entry(
	const PathOpts& opts, WorldPos pos, Lookup&& lookup)
{
#pragma GCC diagnostic ignored "-Wnarrowing"
	for (std::uint16_t z = 0; z < opts.path_xz; ++z) {
		for (std::uint16_t h = 0; h < opts.path_height; ++h) {
			for (std::uint16_t x = 0; x < opts.path_xz; ++x) {
				const WorldPos body {
					pos.x + x,
					pos.y + h,
					pos.z + z
				};
				const auto cell = lookup(body);
				if (!cell) { return std::nullopt; }
				if (!cell->flags.corner_entry()) { return false; }
			}
		}
	}
	return true;
#pragma GCC diagnostic pop
}

template<typename Lookup>
std::optional<bool> valid_standable(const PathOpts& opts, WorldPos pos,
	Lookup&& lookup)
{
	auto feet = opts.flying_paths ? true : valid_footspace(opts, pos, lookup);
	auto body = valid_bodyspace(opts, pos, lookup);
	if (!feet || !body) {
		return std::nullopt;
	}
	return *feet && *body;
}

// Bottom XZ plane of the body prism (h = 0) is all climbable. Footspace
// has no dangerous cells (air is OK: hanging ladder). Remaining body
// cells at h in [1, path_height) still pass valid_bodycell.
template<typename Lookup>
std::optional<bool> valid_climbable(const PathOpts& opts, WorldPos pos,
	Lookup&& lookup)
{
	if (!opts.enable_climbing) { return false; }

	auto feet = valid_climbspace(opts, pos, lookup);
	auto body = valid_bodyspace(opts, pos, lookup);
	if (!feet || !body) {
		return std::nullopt;
	}
	return *feet && *body;
}

template<typename Lookup>
std::optional<bool> valid_standclimb(
	const PathOpts& opts, WorldPos pos, Lookup&& lookup)
{
	auto b1 = valid_standable(opts, pos, lookup);
	auto b2 = valid_climbable(opts, pos, lookup);

	if (!b1 || !b2) { return std::nullopt; }
	if (*b1 || *b2) { return true; }

	return false;
}

// WorldPos fields are int16_t; path_xz / path_height loop offsets are
// uint16_t. Expressions like pos.x - x and pos.x + x must stay signed.
// If the unsigned operand did not fit in int, both sides would convert
// to unsigned and a negative coordinate would wrap (e.g. -5 - 1u).
// uint16_t does fit, so integer promotions make both operands signed
// int. Fail these if that mix ever stops being signed int.
static_assert(sizeof(int) > sizeof(std::uint16_t));
static_assert(std::is_same_v<decltype(std::int16_t{} - std::uint16_t{}), int>);
static_assert(std::is_same_v<decltype(std::int16_t{} + std::uint16_t{}), int>);
static_assert(std::int16_t{-5} - std::uint16_t{1} == -6);
static_assert(std::int16_t{10} + std::uint16_t{2} == 12);

// Same-Y XZ diagonal only (dx and dz nonzero, dy == 0). Cardinals and
// jump/drop return Allow. Dest and both adjacent body columns must
// allow corner_entry (any door-like clip or diagonal arrival is
// Blocked). When closed_diagonals is on, also Blocked if both adjacent
// columns fail valid_standable. lookup(WorldPos) -> optional<NodeInfo>.
template<typename Lookup>
std::optional<bool> valid_horizontal_diagonal(
	const PathOpts& opts, WorldPos cur, WorldPos nxt, Lookup&& lookup)
{
#pragma GCC diagnostic ignored "-Wnarrowing"
	const int dx = nxt.x - cur.x;
	const int dy = nxt.y - cur.y;
	const int dz = nxt.z - cur.z;

	if (dy != 0 || dx == 0 || dz == 0) {
		// Not a horizontal diagonal, or a step up/down.
		return true;
	}

	const WorldPos a {
		cur.x + dx,
		cur.y,
		cur.z,
	};
	const WorldPos b {
		cur.x,
		cur.y,
		cur.z + dz,
	};

	const auto cn = valid_corner_entry(opts, nxt, lookup);
	const auto ca = valid_corner_entry(opts, a, lookup);
	const auto cb = valid_corner_entry(opts, b, lookup);

	if (!cn || !ca || !cb) { return std::nullopt; }
	if (!*cn || !*ca || !*cb) { return false; }

	if (!opts.closed_diagonals) {
		return true;
	}

	const auto oa = valid_standable(opts, a, lookup);
	const auto ob = valid_standable(opts, b, lookup);
	if (!oa || !ob) {
		return std::nullopt;
	}
	if (!*oa && !*ob) {
		return false;
	}

	return true;
#pragma GCC diagnostic pop
}

// Unit-step air corner cut. Cardinals and non-unit steps return Allow.
// For a 2- or 3-axis step, dest and every intermediate feet cell of the
// unit box (2x2 or 2x2x2 minus start) must allow corner_entry.
// When closed_diagonals is on, those mids must also pass valid_standable.
// Any fail is Blocked (unlike valid_horizontal_diagonal, which only
// blocks a closed squeeze when both same-Y faces fail — a 26-dir step
// can otherwise climb through an L-corner via the open +Y face).
template<typename Lookup>
std::optional<bool> valid_3d_diagonal(
	const PathOpts& opts, WorldPos cur, WorldPos nxt, Lookup&& lookup)
{
#pragma GCC diagnostic ignored "-Wnarrowing"
	const int dx = nxt.x - cur.x;
	const int dy = nxt.y - cur.y;
	const int dz = nxt.z - cur.z;
	const int adx = dx < 0 ? -dx : dx;
	const int ady = dy < 0 ? -dy : dy;
	const int adz = dz < 0 ? -dz : dz;

	if (adx > 1 || ady > 1 || adz > 1) {
		return true;
	}
	const int axes = (adx != 0) + (ady != 0) + (adz != 0);
	if (axes <= 1) {
		return true;
	}

	const auto cn = valid_corner_entry(opts, nxt, lookup);
	if (!cn) { return std::nullopt; }
	if (!*cn) { return false; }

	const int nx = dx != 0 ? 2 : 1;
	const int ny = dy != 0 ? 2 : 1;
	const int nz = dz != 0 ? 2 : 1;

	for (int ix = 0; ix < nx; ++ix) {
		const int ox = ix ? dx : 0;
		for (int iy = 0; iy < ny; ++iy) {
			const int oy = iy ? dy : 0;
			for (int iz = 0; iz < nz; ++iz) {
				const int oz = iz ? dz : 0;

				if (ox == 0 && oy == 0 && oz == 0) { continue; }
				if (ox == dx && oy == dy && oz == dz) { continue; }

				const WorldPos mid {
					cur.x + ox,
					cur.y + oy,
					cur.z + oz,
				};

				const auto corner = valid_corner_entry(opts, mid, lookup);
				if (!corner) { return std::nullopt; }
				if (!*corner) { return false; }

				if (!opts.closed_diagonals) {
					continue;
				}

				const auto space = valid_standable(opts, mid, lookup);
				if (!space) { return std::nullopt; }
				if (!*space) { return false; }
			}
		}
	}

	return true;
#pragma GCC diagnostic pop
}

template<typename Lookup, typename Push>
std::optional<bool> push_neighbors_card4(
	const PathOpts& opts, WorldPos pos, Lookup&& lookup, Push&& push)
{
#pragma GCC diagnostic ignored "-Wnarrowing"
	if (opts.flying_paths) { return true; }

	std::array<WorldPos, 4> nbs {{
		{pos.x - 1, pos.y, pos.z},
		{pos.x + 1, pos.y, pos.z},
		{pos.x, pos.y, pos.z - 1},
		{pos.x, pos.y, pos.z + 1}
	}};

	for (const auto& p : nbs) {
		auto stand = valid_standclimb(opts, p, lookup);
		if (!stand) { return std::nullopt; }
		if (*stand) { if (!push(p)) { return false; /* Hit cap. */ }}
	}

	return true;
#pragma GCC diagnostic pop
}

template<typename Lookup, typename Push>
std::optional<bool> push_neighbors_air6(
	const PathOpts& opts, WorldPos pos, Lookup&& lookup, Push&& push)
{
#pragma GCC diagnostic ignored "-Wnarrowing"
	if (!opts.flying_paths || opts.diagonal_paths) { return true; }

	std::array<WorldPos, 6> nbs {{
		{pos.x, pos.y, pos.z - 1},
		{pos.x - 1, pos.y, pos.z},
		{pos.x + 1, pos.y, pos.z},
		{pos.x, pos.y, pos.z + 1},
		{pos.x, pos.y + 1, pos.z},
		{pos.x, pos.y - 1, pos.z},
	}};

	for (const auto& p : nbs) {
		auto stand = valid_standable(opts, p, lookup);
		if (!stand) { return std::nullopt; }
		if (*stand) { if (!push(p)) { return false; /* Hit cap. */ }}
	}

	return true;
#pragma GCC diagnostic pop
}

template<typename Lookup, typename Push>
std::optional<bool> push_neighbors_air26(
	const PathOpts& opts, WorldPos pos, Lookup&& lookup, Push&& push)
{
#pragma GCC diagnostic ignored "-Wnarrowing"
	if (!opts.flying_paths || !opts.diagonal_paths) { return true; }

	// Iterating X-fastest order.
	for (std::int8_t dy = -1; dy <= 1; ++dy) {
		for (std::int8_t dz = -1; dz <= 1; ++dz) {
			for (std::int8_t dx = -1; dx <= 1; ++dx) {
				// Skip origin.
				if (dx == 0 && dy == 0 && dz == 0) { continue; }

				const WorldPos p {
					pos.x + dx,
					pos.y + dy,
					pos.z + dz,
				};
				auto stand = valid_standable(opts, p, lookup);
				auto vdiag = valid_3d_diagonal(opts, pos, p, lookup);
				if (!stand || !vdiag) { return std::nullopt; }
				if (*stand && *vdiag) {
					if (!push(p)) { return false; /* Hit cap. */ }
				}
			}
		}
	}

	return true;
#pragma GCC diagnostic pop
}

template<typename Lookup, typename Push>
std::optional<bool> push_neighbors_hDiag4(
	const PathOpts& opts, WorldPos pos, Lookup&& lookup, Push&& push)
{
#pragma GCC diagnostic ignored "-Wnarrowing"
	if (opts.flying_paths) { return true; }
	if (!opts.diagonal_paths) { return true; }

	std::array<WorldPos, 4> nbs {{
		{pos.x - 1, pos.y, pos.z - 1},
		{pos.x + 1, pos.y, pos.z - 1},
		{pos.x - 1, pos.y, pos.z + 1},
		{pos.x + 1, pos.y, pos.z + 1}
	}};

	for (const auto& p : nbs) {
		auto stand = valid_standable(opts, p, lookup);
		auto vdiag = valid_horizontal_diagonal(opts, pos, p, lookup);
		if (!stand || !vdiag) { return std::nullopt; }
		if (*stand && *vdiag) { if (!push(p)) { return false; /* Hit cap. */ }}
	}

	return true;
#pragma GCC diagnostic pop
}

// Y-changing steps stay 4-dir cardinal XZ (no 3D corners, no pure vertical).
struct Cardinal2D {
	std::int16_t x = 0;
	std::int16_t z = 0;
};
static constexpr std::array<Cardinal2D, 4> kCardinalDirs {{
	{-1, 0}, {1, 0}, {0, -1}, {0, 1},
}};

template<typename Lookup, typename Push>
std::optional<bool> push_neighbors_jump(
	const PathOpts& opts, WorldPos pos, Lookup&& lookup, Push&& push)
{
#pragma GCC diagnostic ignored "-Wnarrowing"
	// If the jump-climb flag is unset, we cannot jump from a climbable, but
	// nonstandable, position.
	if (!opts.jump_climb
		&& valid_climbspace(opts, pos, lookup) == true
		&& valid_footspace(opts, pos, lookup) == false
	) {
		return true;
	}

	// Pre-compute source headroom, used by jump/step-up.
	// Need space to jump (or climb). The jump column is the vertical column
	// directly above our current standing pos.
	std::uint16_t HEADROOM = 0;
	for (std::uint16_t dy = 1; dy <= opts.max_jump; ++dy) {
		const WorldPos nxt {
			pos.x,
			pos.y + dy,
			pos.z
		};
		auto hro = valid_bodyspace(opts, nxt, lookup);
		if (!hro) { return std::nullopt; }
		if (!*hro) { break; }
		++HEADROOM; // Guaranteed <= max jump.
	}

	// If the flag is unset, we are allowed to squeeze past the obstacle at the
	// top of the jump: the L-squeeze. This means +1 free headroom without check.
	if (!opts.closed_verticals && HEADROOM < opts.max_jump) {
		++HEADROOM;
	}

	// Jump/step-up.
	for (const auto& dir : kCardinalDirs) {
		for (std::uint16_t dy = 1; dy <= HEADROOM; ++dy) {
			const WorldPos p {
				pos.x + dir.x,
				pos.y + dy,
				pos.z + dir.z
			};
			auto stand = valid_standable(opts, p, lookup);
			auto jump = opts.jump_climb ? valid_climbable(opts, p, lookup) : false;
			if (!stand || !jump) { return std::nullopt; }
			if (*stand || *jump) {
				if (!push(p)) { return false; /* Hit cap. */ }
				break; // Found floor, rest of this column is irrelevant.
			}
		}
	}

	return true;
#pragma GCC diagnostic pop
}

template<typename Lookup, typename Push>
std::optional<bool> push_neighbors_drop(
	const PathOpts& opts, WorldPos pos, Lookup&& lookup, Push&& push)
{
#pragma GCC diagnostic ignored "-Wnarrowing"
	// If jump-drop flag is unset, we cannot drop from a climbable, but
	// nonstandable, position.
	if (!opts.jump_drop
		&& valid_climbspace(opts, pos, lookup) == true
		&& valid_footspace(opts, pos, lookup) == false
	) {
		return true;
	}

	// Drop/step-down.
	for (const auto& dir : kCardinalDirs) {
		// First check that the flat horizontal is a valid body-space.
		if (opts.closed_verticals) {
			const WorldPos nxt {pos.x + dir.x, pos.y, pos.z + dir.z};
			auto hro = valid_bodyspace(opts, nxt, lookup);
			if (!hro) { return std::nullopt; }
			if (!*hro) { continue; /* Cannot use this dir's column. */ }
		}

		for (std::uint16_t dy = 1; dy <= opts.max_drop; ++dy) {
			const WorldPos p {
				pos.x + dir.x,
				pos.y - dy,
				pos.z + dir.z
			};

			// Footspace and bodyspace need to be checked separately because we can
			// only successfully find a floor if footspace is true. But if footspace
			// is false, that must not fail the column (footspace will be false all
			// the way down until floor). However, if bodyspace is false at any point
			// in the column (and we didn't find floor), then we have to fail it.
			// This is also supposed to solve the overhanging-ledge case, in which
			// footspace will be false for one or more steps before eventually finding
			// a floor. Only the bodyspace check can tell us that we really don't have
			// space to drop down, here.
			auto stand = valid_footspace(opts, p, lookup);
			auto vbody = valid_bodyspace(opts, p, lookup);
			auto vdrop = opts.jump_drop ? valid_climbspace(opts, p, lookup) : false;
			if (!stand || !vbody || !vdrop) { return std::nullopt; }
			if (!*vbody) { break; } // Skip rest of this column dir.
			if (*stand || *vdrop) {
				if (!push(p)) { return false; /* Hit cap. */ }
				break; // Found floor/drop, rest of this column is irrelevant.
			}
		}
	}

	return true;
#pragma GCC diagnostic pop
}

template<typename Lookup, typename Push>
std::optional<bool> push_neighbors_jdvance( // jd = jump/drop
	const PathOpts& opts, WorldPos pos, Lookup&& lookup, Push&& push)
{
#pragma GCC diagnostic ignored "-Wnarrowing"
	if (opts.flying_paths) { return true; }
	if (opts.max_jump == 0 && opts.max_drop == 0) { return true; }

	auto jump = push_neighbors_jump(opts, pos, lookup, push);
	auto drop = push_neighbors_drop(opts, pos, lookup, push);
	if (!jump || !drop) { return std::nullopt; }
	if (!*jump || !*drop) { return false; } // Push failure, should not happen.

	return true;
#pragma GCC diagnostic pop
}

template<typename Lookup, typename Push>
std::optional<bool> push_neighbors_climb(
	const PathOpts& opts, WorldPos pos, Lookup&& lookup, Push&& push)
{
#pragma GCC diagnostic ignored "-Wnarrowing"
	if (opts.flying_paths) { return true; }
	if (!opts.enable_climbing) { return true; }

	std::array<WorldPos, 2> nbs {{
		{pos.x, pos.y + 1, pos.z},
		{pos.x, pos.y - 1, pos.z},
	}};

	for (const auto& p : nbs) {
		auto climb = valid_climbable(opts, p, lookup);
		if (!climb) { return std::nullopt; }
		if (*climb) { if (!push(p)) { return false; /* Hit cap. */ }}
	}

	return true;
#pragma GCC diagnostic pop
}

// Reverse of card4: dest of u→v is v. If v is standclimb, every cardinal
// neighbor of v is a predecessor (forward does not check the source).
template<typename Lookup, typename Push>
std::optional<bool> push_reverse_neighbors_card4(
	const PathOpts& opts, WorldPos pos, Lookup&& lookup, Push&& push)
{
#pragma GCC diagnostic ignored "-Wnarrowing"
	if (opts.flying_paths) { return true; }

	auto stand = valid_standclimb(opts, pos, lookup);
	if (!stand) { return std::nullopt; }
	if (!*stand) { return true; }

	std::array<WorldPos, 4> nbs {{
		{pos.x - 1, pos.y, pos.z},
		{pos.x + 1, pos.y, pos.z},
		{pos.x, pos.y, pos.z - 1},
		{pos.x, pos.y, pos.z + 1}
	}};

	for (const auto& u : nbs) {
		if (!push(u)) { return false; /* Hit cap. */ }
	}

	return true;
#pragma GCC diagnostic pop
}

// Reverse of air6: dest of u→v is v. If v is standable, every unit
// neighbor is a predecessor.
template<typename Lookup, typename Push>
std::optional<bool> push_reverse_neighbors_air6(
	const PathOpts& opts, WorldPos pos, Lookup&& lookup, Push&& push)
{
#pragma GCC diagnostic ignored "-Wnarrowing"
	if (!opts.flying_paths || opts.diagonal_paths) { return true; }

	auto stand = valid_standable(opts, pos, lookup);
	if (!stand) { return std::nullopt; }
	if (!*stand) { return true; }

	std::array<WorldPos, 6> nbs {{
		{pos.x, pos.y, pos.z - 1},
		{pos.x - 1, pos.y, pos.z},
		{pos.x + 1, pos.y, pos.z},
		{pos.x, pos.y, pos.z + 1},
		{pos.x, pos.y + 1, pos.z},
		{pos.x, pos.y - 1, pos.z},
	}};

	for (const auto& u : nbs) {
		if (!push(u)) { return false; /* Hit cap. */ }
	}

	return true;
#pragma GCC diagnostic pop
}

// Reverse of air26: dest-check is standable(v) plus the diagonal gate
// from u (the predecessor) toward v (corner_entry always;
// closed_diagonals inside the gate).
template<typename Lookup, typename Push>
std::optional<bool> push_reverse_neighbors_air26(
	const PathOpts& opts, WorldPos pos, Lookup&& lookup, Push&& push)
{
#pragma GCC diagnostic ignored "-Wnarrowing"
	if (!opts.flying_paths || !opts.diagonal_paths) { return true; }

	auto stand = valid_standable(opts, pos, lookup);
	if (!stand) { return std::nullopt; }
	if (!*stand) { return true; }

	for (std::int8_t dy = -1; dy <= 1; ++dy) {
		for (std::int8_t dz = -1; dz <= 1; ++dz) {
			for (std::int8_t dx = -1; dx <= 1; ++dx) {
				if (dx == 0 && dy == 0 && dz == 0) { continue; }

				const WorldPos u {
					pos.x + dx,
					pos.y + dy,
					pos.z + dz,
				};
				auto vdiag = valid_3d_diagonal(opts, u, pos, lookup);
				if (!vdiag) { return std::nullopt; }
				if (*vdiag) {
					if (!push(u)) { return false; /* Hit cap. */ }
				}
			}
		}
	}

	return true;
#pragma GCC diagnostic pop
}

// Reverse of hDiag4: dest-check is standable(v) plus the diagonal gate
// from u toward v (corner_entry always; closed_diagonals inside the gate).
template<typename Lookup, typename Push>
std::optional<bool> push_reverse_neighbors_hDiag4(
	const PathOpts& opts, WorldPos pos, Lookup&& lookup, Push&& push)
{
#pragma GCC diagnostic ignored "-Wnarrowing"
	if (opts.flying_paths) { return true; }
	if (!opts.diagonal_paths) { return true; }

	auto stand = valid_standable(opts, pos, lookup);
	if (!stand) { return std::nullopt; }
	if (!*stand) { return true; }

	std::array<WorldPos, 4> nbs {{
		{pos.x - 1, pos.y, pos.z - 1},
		{pos.x + 1, pos.y, pos.z - 1},
		{pos.x - 1, pos.y, pos.z + 1},
		{pos.x + 1, pos.y, pos.z + 1}
	}};

	for (const auto& u : nbs) {
		auto vdiag = valid_horizontal_diagonal(opts, u, pos, lookup);
		if (!vdiag) { return std::nullopt; }
		if (*vdiag) { if (!push(u)) { return false; /* Hit cap. */ }}
	}

	return true;
#pragma GCC diagnostic pop
}

// Reverse of climb: edge u→v exists iff v is climbable and u = v ± (0,1,0).
// Do not require u climbable.
template<typename Lookup, typename Push>
std::optional<bool> push_reverse_neighbors_climb(
	const PathOpts& opts, WorldPos pos, Lookup&& lookup, Push&& push)
{
#pragma GCC diagnostic ignored "-Wnarrowing"
	if (opts.flying_paths) { return true; }
	if (!opts.enable_climbing) { return true; }

	auto climb = valid_climbable(opts, pos, lookup);
	if (!climb) { return std::nullopt; }
	if (!*climb) { return true; }

	std::array<WorldPos, 2> nbs {{
		{pos.x, pos.y + 1, pos.z},
		{pos.x, pos.y - 1, pos.z},
	}};

	for (const auto& u : nbs) {
		if (!push(u)) { return false; /* Hit cap. */ }
	}

	return true;
#pragma GCC diagnostic pop
}

// v is a jump landing from u. Accept u only if forward jump from u in
// that cardinal would push v as the first hit (HEADROOM, closed_verticals,
// jump_climb source ban).
template<typename Lookup, typename Push>
std::optional<bool> push_reverse_neighbors_jump(
	const PathOpts& opts, WorldPos pos, Lookup&& lookup, Push&& push)
{
#pragma GCC diagnostic ignored "-Wnarrowing"
	if (opts.max_jump == 0) { return true; }

	auto stand_v = valid_standable(opts, pos, lookup);
	auto jump_v = opts.jump_climb ? valid_climbable(opts, pos, lookup) : false;
	if (!stand_v || !jump_v) { return std::nullopt; }
	if (!*stand_v && !*jump_v) { return true; }

	for (const auto& dir : kCardinalDirs) {
		for (std::uint16_t dy = 1; dy <= opts.max_jump; ++dy) {
			const WorldPos u {
				pos.x - dir.x,
				pos.y - dy,
				pos.z - dir.z
			};

			if (!opts.jump_climb
				&& valid_climbspace(opts, u, lookup) == true
				&& valid_footspace(opts, u, lookup) == false
			) {
				continue;
			}

			std::uint16_t HEADROOM = 0;
			for (std::uint16_t h = 1; h <= opts.max_jump; ++h) {
				const WorldPos nxt {
					u.x,
					u.y + h,
					u.z
				};
				auto hro = valid_bodyspace(opts, nxt, lookup);
				if (!hro) { return std::nullopt; }
				if (!*hro) { break; }
				++HEADROOM;
			}
			if (!opts.closed_verticals && HEADROOM < opts.max_jump) {
				++HEADROOM;
			}
			if (dy > HEADROOM) { continue; }

			bool first = true;
			for (std::uint16_t h = 1; h < dy; ++h) {
				const WorldPos p {
					pos.x,
					u.y + h,
					pos.z
				};
				auto stand = valid_standable(opts, p, lookup);
				auto jump = opts.jump_climb
					? valid_climbable(opts, p, lookup) : false;
				if (!stand || !jump) { return std::nullopt; }
				if (*stand || *jump) {
					first = false;
					break;
				}
			}
			if (!first) { continue; }

			if (!push(u)) { return false; /* Hit cap. */ }
		}
	}

	return true;
#pragma GCC diagnostic pop
}

// v is a drop landing from u. Dual of reverse jump with max_drop, L-lip,
// dest-column body-fail, and jump_drop source ban.
template<typename Lookup, typename Push>
std::optional<bool> push_reverse_neighbors_drop(
	const PathOpts& opts, WorldPos pos, Lookup&& lookup, Push&& push)
{
#pragma GCC diagnostic ignored "-Wnarrowing"
	if (opts.max_drop == 0) { return true; }

	for (const auto& dir : kCardinalDirs) {
		for (std::uint16_t dy = 1; dy <= opts.max_drop; ++dy) {
			const WorldPos u {
				pos.x - dir.x,
				pos.y + dy,
				pos.z - dir.z
			};

			if (!opts.jump_drop
				&& valid_climbspace(opts, u, lookup) == true
				&& valid_footspace(opts, u, lookup) == false
			) {
				continue;
			}

			if (opts.closed_verticals) {
				const WorldPos lip {pos.x, u.y, pos.z};
				auto hro = valid_bodyspace(opts, lip, lookup);
				if (!hro) { return std::nullopt; }
				if (!*hro) { continue; }
			}

			bool first = true;
			for (std::uint16_t h = 1; h < dy; ++h) {
				const WorldPos p {
					pos.x,
					u.y - h,
					pos.z
				};
				auto stand = valid_footspace(opts, p, lookup);
				auto vbody = valid_bodyspace(opts, p, lookup);
				auto vdrop = opts.jump_drop
					? valid_climbspace(opts, p, lookup) : false;
				if (!stand || !vbody || !vdrop) { return std::nullopt; }
				if (!*vbody) {
					first = false;
					break;
				}
				if (*stand || *vdrop) {
					first = false;
					break;
				}
			}
			if (!first) { continue; }

			auto stand = valid_footspace(opts, pos, lookup);
			auto vbody = valid_bodyspace(opts, pos, lookup);
			auto vdrop = opts.jump_drop
				? valid_climbspace(opts, pos, lookup) : false;
			if (!stand || !vbody || !vdrop) { return std::nullopt; }
			if (!*vbody) { continue; }
			if (*stand || *vdrop) {
				if (!push(u)) { return false; /* Hit cap. */ }
			}
		}
	}

	return true;
#pragma GCC diagnostic pop
}

template<typename Lookup, typename Push>
std::optional<bool> push_reverse_neighbors_jdvance(
	const PathOpts& opts, WorldPos pos, Lookup&& lookup, Push&& push)
{
#pragma GCC diagnostic ignored "-Wnarrowing"
	if (opts.flying_paths) { return true; }
	if (opts.max_jump == 0 && opts.max_drop == 0) { return true; }

	auto jump = push_reverse_neighbors_jump(opts, pos, lookup, push);
	auto drop = push_reverse_neighbors_drop(opts, pos, lookup, push);
	if (!jump || !drop) { return std::nullopt; }
	if (!*jump || !*drop) { return false; }

	return true;
#pragma GCC diagnostic pop
}

inline bool in_search_cuboid(const PathOpts& opts, WorldPos p)
{
	if (opts.search_distance == 0) {
		return true;
	}
	return p.x >= opts.search_min.x && p.x <= opts.search_max.x
		&& p.y >= opts.search_min.y && p.y <= opts.search_max.y
		&& p.z >= opts.search_min.z && p.z <= opts.search_max.z;
}

} // namespace detail

// Snap pos to the nearest standable/climbable origin whose body AABB
// contains pos. True + out: origin (may equal pos). Empty: need-data.
// False: every in-range candidate had map data and all failed.
template<typename Lookup>
std::optional<bool> snap_standable(
	const PathOpts& opts, WorldPos pos, Lookup&& lookup, WorldPos& out)
{
#pragma GCC diagnostic ignored "-Wnarrowing"
	auto exact = detail::valid_standclimb(opts, pos, lookup);
	if (!exact) {
		return std::nullopt;
	}
	if (*exact) {
		out = pos;
		return true;
	}

	bool found = false;
	bool missing = false;
	WorldPos best {};
	std::uint32_t best_d2 = 0;
	std::uint32_t miss_d2 = 0;

	// X-fastest. Skip (0,0,0): already known-invalid.
	for (std::uint16_t z = 0; z < opts.path_xz; ++z) {
		for (std::uint16_t h = 0; h < opts.path_height; ++h) {
			for (std::uint16_t x = 0; x < opts.path_xz; ++x) {
				if (x == 0 && h == 0 && z == 0) {
					continue;
				}
				const WorldPos origin {
					pos.x - x,
					pos.y - h,
					pos.z - z
				};
				const std::uint32_t d2 = x * x + h * h + z * z;
				auto ok = detail::valid_standclimb(opts, origin, lookup);
				if (!ok) {
					if (!missing || d2 < miss_d2) {
						miss_d2 = d2;
					}
					missing = true;
					continue;
				}
				if (!*ok) {
					continue;
				}
				if (!found || d2 < best_d2) {
					found = true;
					best = origin;
					best_d2 = d2;
				}
			}
		}
	}

	if (found && !(missing && miss_d2 < best_d2)) {
		out = best;
		return true;
	}
	if (missing) {
		return std::nullopt;
	}
	return false;
#pragma GCC diagnostic pop
}

// Returns: empty if map data missing (need data fetch); else number of valid
// neighbors. Reads the map via lookup. Only standable neighbors are returned.
// Flying is exclusive of the ground lattice: 6-dir or 26-dir unit steps.
template<typename Lookup>
std::optional<std::size_t> valid_neighbors(const PathOpts& opts, WorldPos pos,
	WorldPos* out, std::size_t cap, Lookup&& lookup)
{
	std::size_t n = 0;
	const auto push = [&](WorldPos nxt) {
		if (!detail::in_search_cuboid(opts, nxt)) { return true; }
		if (n >= cap) { return false; }
		out[n] = nxt;
		++n;
		return true;
	};

	// These functions return false if push fails.
	// That should never happen, it is an error in program logic.
	// Push into a fixed-size array never fails if it's big enough.
	auto r1 = detail::push_neighbors_card4(opts, pos, lookup, push);
	auto r2 = detail::push_neighbors_hDiag4(opts, pos, lookup, push);
	auto r3 = detail::push_neighbors_jdvance(opts, pos, lookup, push);
	auto r4 = detail::push_neighbors_climb(opts, pos, lookup, push);
	auto r5 = detail::push_neighbors_air6(opts, pos, lookup, push);
	auto r6 = detail::push_neighbors_air26(opts, pos, lookup, push);
	if (!r1 || !r2 || !r3 || !r4 || !r5 || !r6) { return std::nullopt; }

	return n; // Total neighbors pushed.
}

// Incoming edges in G (outgoing in G^R): u such that v is in
// valid_neighbors(u). Jump/drop/climb are directed; do not call
// valid_neighbors for the backward side. Cuboid prune still in push.
template<typename Lookup>
std::optional<std::size_t> valid_reverse_neighbors(const PathOpts& opts,
	WorldPos pos, WorldPos* out, std::size_t cap, Lookup&& lookup)
{
	std::size_t n = 0;
	const auto push = [&](WorldPos nxt) {
		if (!detail::in_search_cuboid(opts, nxt)) { return true; }
		if (n >= cap) { return false; }
		out[n] = nxt;
		++n;
		return true;
	};

	auto r1 = detail::push_reverse_neighbors_card4(opts, pos, lookup, push);
	auto r2 = detail::push_reverse_neighbors_hDiag4(opts, pos, lookup, push);
	auto r3 = detail::push_reverse_neighbors_jdvance(opts, pos, lookup, push);
	auto r4 = detail::push_reverse_neighbors_climb(opts, pos, lookup, push);
	auto r5 = detail::push_reverse_neighbors_air6(opts, pos, lookup, push);
	auto r6 = detail::push_reverse_neighbors_air26(opts, pos, lookup, push);
	if (!r1 || !r2 || !r3 || !r4 || !r5 || !r6) { return std::nullopt; }

	return n;
}

namespace heuristic {

// Fixed: 1. Euclidean: 3D length of the WorldPos delta.
float edge_cost(WorldPos from, WorldPos to, const PathOpts& opts);

// Ban inadmissible named heuristics for this neighborhood / jump-drop.
// Unknown names are a parse error; this only reverts known-but-wrong.
HeuristicKind resolve_heuristic(const PathOpts& opts);

float heuristic(WorldPos a, WorldPos b, const PathOpts& opts);

} // namespace heuristic

} // namespace cpp
