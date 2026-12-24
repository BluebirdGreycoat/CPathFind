#pragma once

// Per-CID collision shapes: interned unrotated boxes plus a helper that
// applies param2. The raycast kernel never rotates; occupancy asks this
// helper for AABBs, then slab-tests them.

#include "aabb.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include <boost/container/small_vector.hpp>

namespace cpp {

enum class NodeBoxKind : std::uint8_t {
	Regular = 0,
	Fixed = 1,
	Wallmounted = 2,
	Leveled = 3,
	Connected = 4,
};

// Matches engine ContentParamType2 / Lua paramtype2 strings.
enum class ParamType2 : std::uint8_t {
	None = 0,
	Full,
	FlowingLiquid,
	Facedir,
	Wallmounted,
	Leveled,
	Degrotate,
	MeshOptions,
	Color,
	ColoredFacedir,
	ColoredWallmounted,
	GlasslikeLiquidLevel,
	ColoredDegrotate,
	FourDir,
	Colored4Dir,
};

// Engine NodeBox::reset wallmounted defaults, in node units (BS/10).
inline constexpr Aabb kWallTopDefault {
	Vec3f { -0.5f, 0.5f - (1.f / 16.f), -0.5f },
	Vec3f { 0.5f, 0.5f, 0.5f },
};
inline constexpr Aabb kWallBottomDefault {
	Vec3f { -0.5f, -0.5f, -0.5f },
	Vec3f { 0.5f, -0.5f + (1.f / 16.f), 0.5f },
};
inline constexpr Aabb kWallSideDefault {
	Vec3f { -0.5f, -0.5f, -0.5f },
	Vec3f { -0.5f + (1.f / 16.f), 0.5f, 0.5f },
};

inline constexpr Aabb kFullNodeBox {
	Vec3f { -0.5f, -0.5f, -0.5f },
	Vec3f { 0.5f, 0.5f, 0.5f },
};

// Unrotated collision geometry for one interned shape. shape_id 0 is
// regular (no interned entry): occupancy treats that as a solid cube.
struct CidBoxShape {
	NodeBoxKind type = NodeBoxKind::Regular;
	std::uint8_t leveled = 0;
	boost::container::small_vector<Aabb, 4> boxes {};
	Aabb wall_top = kWallTopDefault;
	Aabb wall_bottom = kWallBottomDefault;
	Aabb wall_side = kWallSideDefault;

	friend bool operator==(const CidBoxShape&, const CidBoxShape&) = default;
};

// Load-time intern. Slot 0 is unused so a stored id of 0 stays "regular".
class CidBoxIntern {
public:
	CidBoxIntern()
	{
		shapes_.emplace_back();
	}

	// Regular (or a single full-cube fixed box) returns 0.
	std::uint16_t intern(const CidBoxShape& s)
	{
		if (s.type == NodeBoxKind::Regular) {
			return 0;
		}
		if (s.type == NodeBoxKind::Fixed && s.boxes.size() == 1
				&& s.boxes[0] == kFullNodeBox) {
			return 0;
		}
		for (std::uint16_t i = 1; i < shapes_.size(); ++i) {
			if (shapes_[i] == s) {
				return i;
			}
		}
		if (shapes_.size() >= 65535) {
			return 0;
		}
		const auto id = static_cast<std::uint16_t>(shapes_.size());
		shapes_.push_back(s);
		return id;
	}

	const CidBoxShape& get(std::uint16_t id) const
	{
		if (id == 0 || id >= shapes_.size()) {
			return shapes_.front();
		}
		return shapes_[id];
	}

	std::vector<CidBoxShape> release()
	{
		return std::move(shapes_);
	}

	void assign(std::vector<CidBoxShape> shapes)
	{
		shapes_ = std::move(shapes);
		if (shapes_.empty()) {
			shapes_.emplace_back();
		}
	}

private:
	std::vector<CidBoxShape> shapes_;
};

namespace detail {

inline Vec3f rotate_xz(Vec3f p, float degrees)
{
	const float rad = degrees * (3.14159265358979323846f / 180.f);
	const float cs = std::cos(rad);
	const float sn = std::sin(rad);
	return Vec3f { p.x * cs - p.z * sn, p.y, p.x * sn + p.z * cs };
}

inline Vec3f rotate_yz(Vec3f p, float degrees)
{
	const float rad = degrees * (3.14159265358979323846f / 180.f);
	const float cs = std::cos(rad);
	const float sn = std::sin(rad);
	return Vec3f { p.x, p.y * cs - p.z * sn, p.y * sn + p.z * cs };
}

inline Vec3f rotate_xy(Vec3f p, float degrees)
{
	const float rad = degrees * (3.14159265358979323846f / 180.f);
	const float cs = std::cos(rad);
	const float sn = std::sin(rad);
	return Vec3f { p.x * cs - p.y * sn, p.x * sn + p.y * cs, p.z };
}

inline Aabb rotate_aabb_xz(Aabb b, float degrees)
{
	return aabb_repaired(Aabb {
		rotate_xz(b.min, degrees),
		rotate_xz(b.max, degrees),
	});
}

inline Aabb rotate_aabb_yz(Aabb b, float degrees)
{
	return aabb_repaired(Aabb {
		rotate_yz(b.min, degrees),
		rotate_yz(b.max, degrees),
	});
}

inline Aabb rotate_aabb_xy(Aabb b, float degrees)
{
	return aabb_repaired(Aabb {
		rotate_xy(b.min, degrees),
		rotate_xy(b.max, degrees),
	});
}

// Engine wallmounted_to_facedir[8].
inline constexpr std::uint8_t kWallmountedToFacedir[8] = {
	20, 0, 17, 15, 8, 6, 21, 1,
};

// Engine getFaceDir(..., allow_wallmounted=true) for FIXED/LEVELED.
inline std::uint8_t face_dir(ParamType2 pt2, std::uint8_t param2)
{
	switch (pt2) {
	case ParamType2::Facedir:
	case ParamType2::ColoredFacedir:
		return static_cast<std::uint8_t>((param2 & 0x1F) % 24);
	case ParamType2::FourDir:
	case ParamType2::Colored4Dir:
		return static_cast<std::uint8_t>(param2 & 0x03);
	case ParamType2::Wallmounted:
	case ParamType2::ColoredWallmounted: {
		const std::uint8_t w = std::min<std::uint8_t>(
			static_cast<std::uint8_t>(param2 & 0x07), 7);
		return kWallmountedToFacedir[w];
	}
	default:
		return 0;
	}
}

inline Aabb apply_facedir(Aabb box, std::uint8_t facedir)
{
	const std::uint8_t axisdir = static_cast<std::uint8_t>(facedir >> 2);
	facedir = static_cast<std::uint8_t>(facedir & 0x03);
	if (facedir == 1) {
		box = rotate_aabb_xz(box, -90.f);
	} else if (facedir == 2) {
		box = rotate_aabb_xz(box, 180.f);
	} else if (facedir == 3) {
		box = rotate_aabb_xz(box, 90.f);
	}
	switch (axisdir) {
	case 1:
		box = rotate_aabb_yz(box, 90.f);
		break;
	case 2:
		box = rotate_aabb_yz(box, -90.f);
		break;
	case 3:
		box = rotate_aabb_xy(box, -90.f);
		break;
	case 4:
		box = rotate_aabb_xy(box, 90.f);
		break;
	case 5:
		box = rotate_aabb_xy(box, -180.f);
		break;
	default:
		break;
	}
	return box;
}

inline int push_box(Aabb* out, int cap, int n, Aabb box)
{
	if (n >= cap) {
		return n;
	}
	out[n] = aabb_repaired(box);
	return n + 1;
}

inline std::uint8_t leveled_height(const CidBoxShape& shape, ParamType2 pt2,
	std::uint8_t param2)
{
	if (pt2 == ParamType2::Leveled) {
		const std::uint8_t level = static_cast<std::uint8_t>(param2 & 0x7F);
		if (level != 0) {
			return level;
		}
	}
	return shape.leveled;
}

} // namespace detail

// Write node-center-relative AABBs after param2 rotation. Returns how
// many were written (0 if none / cap is 0). Regular shapes write one
// full cube. Connected writes `fixed` only (no neighbor rails).
inline int rotate_collision_boxes(const CidBoxShape& shape, ParamType2 pt2,
	std::uint8_t param2, Aabb* out, int cap)
{
	if (out == nullptr || cap <= 0) {
		return 0;
	}
	int n = 0;
	if (shape.type == NodeBoxKind::Regular) {
		return detail::push_box(out, cap, n, kFullNodeBox);
	}
	if (shape.type == NodeBoxKind::Fixed
			|| shape.type == NodeBoxKind::Leveled
			|| shape.type == NodeBoxKind::Connected) {
		const std::uint8_t facedir = (shape.type == NodeBoxKind::Connected)
			? 0
			: detail::face_dir(pt2, param2);
		const std::uint8_t level = (shape.type == NodeBoxKind::Leveled)
			? detail::leveled_height(shape, pt2, param2)
			: 0;
		for (Aabb box : shape.boxes) {
			if (shape.type == NodeBoxKind::Leveled) {
				box.max.y = -0.5f + static_cast<float>(level) / 64.f;
			}
			if (shape.type != NodeBoxKind::Connected) {
				box = detail::apply_facedir(box, facedir);
			}
			n = detail::push_box(out, cap, n, box);
		}
		return n;
	}
	if (shape.type == NodeBoxKind::Wallmounted) {
		const std::uint8_t wall = std::min<std::uint8_t>(
			static_cast<std::uint8_t>(param2 & 0x07), 7);
		Aabb box;
		if (wall == 0 || wall == 6) {
			box = shape.wall_top;
			if (wall == 6) {
				box = detail::rotate_aabb_xz(box, 90.f);
			}
		} else if (wall == 1 || wall == 7) {
			box = shape.wall_bottom;
			if (wall == 7) {
				box = detail::rotate_aabb_xz(box, -90.f);
			}
		} else {
			box = shape.wall_side;
			if (wall == 2) {
				box = detail::rotate_aabb_xz(box, 180.f);
			} else if (wall == 4) {
				box = detail::rotate_aabb_xz(box, -90.f);
			} else if (wall == 5) {
				box = detail::rotate_aabb_xz(box, 90.f);
			}
			// wall == 3: -X, rotateXZBy(0)
		}
		return detail::push_box(out, cap, n, box);
	}
	return 0;
}

} // namespace cpp
