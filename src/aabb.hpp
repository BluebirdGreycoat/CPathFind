#pragma once

// Node-unit AABBs and points. Luanti node (x,y,z) is centered at
// (x,y,z) and occupies [x±0.5]. No engine BS scaling.

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace cpp {

struct Vec3f {
	float x = 0;
	float y = 0;
	float z = 0;

	friend bool operator==(const Vec3f&, const Vec3f&) = default;
};

struct Aabb {
	Vec3f min {};
	Vec3f max {};

	friend bool operator==(const Aabb&, const Aabb&) = default;
};

inline Vec3f node_center(int x, int y, int z)
{
	return Vec3f {
		static_cast<float>(x),
		static_cast<float>(y),
		static_cast<float>(z),
	};
}

inline Aabb aabb_repaired(Aabb b)
{
	if (b.min.x > b.max.x) {
		std::swap(b.min.x, b.max.x);
	}
	if (b.min.y > b.max.y) {
		std::swap(b.min.y, b.max.y);
	}
	if (b.min.z > b.max.z) {
		std::swap(b.min.z, b.max.z);
	}
	return b;
}

inline Aabb aabb_translated(Aabb b, Vec3f p)
{
	b.min.x += p.x;
	b.min.y += p.y;
	b.min.z += p.z;
	b.max.x += p.x;
	b.max.y += p.y;
	b.max.z += p.z;
	return b;
}

inline Aabb node_cube(int x, int y, int z)
{
	const Vec3f c = node_center(x, y, z);
	return Aabb {
		Vec3f { c.x - 0.5f, c.y - 0.5f, c.z - 0.5f },
		Vec3f { c.x + 0.5f, c.y + 0.5f, c.z + 0.5f },
	};
}

// True if the segment orig→dest (t in [0,1]) hits the AABB.
// t_hit, when non-null, receives the entry t on a hit.
inline bool aabb_intersect_segment(Vec3f orig, Vec3f dest, const Aabb& box,
	float* t_hit = nullptr)
{
	const float dx = dest.x - orig.x;
	const float dy = dest.y - orig.y;
	const float dz = dest.z - orig.z;
	float tmin = 0.f;
	float tmax = 1.f;

	auto slab = [&](float o, float d, float mn, float mx) -> bool {
		if (d == 0.f) {
			return o >= mn && o <= mx;
		}
		float t0 = (mn - o) / d;
		float t1 = (mx - o) / d;
		if (t0 > t1) {
			std::swap(t0, t1);
		}
		tmin = std::max(tmin, t0);
		tmax = std::min(tmax, t1);
		return tmin <= tmax;
	};

	if (!slab(orig.x, dx, box.min.x, box.max.x)
			|| !slab(orig.y, dy, box.min.y, box.max.y)
			|| !slab(orig.z, dz, box.min.z, box.max.z)) {
		return false;
	}
	if (t_hit != nullptr) {
		*t_hit = tmin;
	}
	return true;
}

} // namespace cpp
