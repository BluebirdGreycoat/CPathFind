// Microbench for ray_clear_many Extra occupancy grid vs live occ().
// Extra is prebuilt once per scene (out of the timed loop). Both
// backends see the same snap; OccupancyGrid::Off ignores Extra class
// bytes. Builds worlds from whole MapBlocks, not per-voxel COW.

#include "raycast_bulk.hpp"
#include "raycast_nested.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <boost/random/linear_congruential.hpp>
#include <boost/random/uniform_int.hpp>

using cpp::Aabb;
using cpp::BlockPos;
using cpp::BlockPosHash;
using cpp::MapBlock;
using cpp::MapBlockExtra;
using cpp::MapBlockSnap;
using cpp::MapInt;
using cpp::MapNode;
using cpp::Vec3f;
using cpp::WorldPos;
using cpp::fill_mapblock_extra;
using cpp::kMapBlockNodes;
using cpp::kMapBlockSize;
using cpp::raycast::OccupancyGrid;
using cpp::raycast::VoxelClass;
using cpp::raycast::ray_clear_grid;
using cpp::raycast::ray_clear_many;
using cpp::raycast::ray_clear_nested;
using cpp::node_center;
using cpp::world_local;
using cpp::world_to_block;

namespace {

constexpr std::uint16_t kAir = 0;
constexpr std::uint16_t kSolid = 1;
constexpr std::uint16_t kSlab = 2;

WorldPos P(int x, int y, int z)
{
	return WorldPos {
		static_cast<MapInt>(x),
		static_cast<MapInt>(y),
		static_cast<MapInt>(z),
	};
}

struct Occ {
	VoxelClass classify(const MapNode& node) const
	{
		if (node.param0 == kAir) {
			return VoxelClass::Skip;
		}
		if (node.param0 == kSolid) {
			return VoxelClass::Solid;
		}
		if (node.param0 == kSlab) {
			return VoxelClass::Custom;
		}
		return VoxelClass::Skip;
	}

	int operator()(WorldPos, const MapNode& node, Aabb* out, int cap) const
	{
		if (node.param0 == kAir) {
			return 0;
		}
		if (node.param0 == kSolid) {
			return -1;
		}
		if (node.param0 == kSlab) {
			if (cap < 1) {
				return 0;
			}
			out[0] = Aabb {
				Vec3f { -0.5f, -0.5f, -0.5f },
				Vec3f { 0.5f, 0.f, 0.5f },
			};
			return 1;
		}
		return 0;
	}
};

class World {
public:
	const MapBlock* get(BlockPos bp) const
	{
		const auto it = blocks_.find(bp);
		if (it == blocks_.end()) {
			return nullptr;
		}
		return it->second.get();
	}

	MapBlockSnap snap(BlockPos bp) const
	{
		MapBlockSnap out;
		out.block = get(bp);
		if (const auto it = extras_.find(bp); it != extras_.end()) {
			out.extra = it->second.get();
		}
		return out;
	}

	void install_occupancy()
	{
		extras_.clear();
		for (const auto& [bp, block] : blocks_) {
			auto extra = std::make_shared<MapBlockExtra>();
			fill_mapblock_extra(*block, Occ {}, extra.get());
			extras_[bp] = std::move(extra);
		}
	}

	void fill_blocks(BlockPos bmin, BlockPos bmax, std::uint16_t cid)
	{
		std::array<MapNode, kMapBlockNodes> proto {};
		for (auto& n : proto) {
			n.param0 = cid;
		}
		for (int z = bmin.z; z <= bmax.z; ++z) {
			for (int y = bmin.y; y <= bmax.y; ++y) {
				for (int x = bmin.x; x <= bmax.x; ++x) {
					const BlockPos bp {
						static_cast<MapInt>(x),
						static_cast<MapInt>(y),
						static_cast<MapInt>(z),
					};
					blocks_[bp] = std::make_unique<MapBlock>(proto);
				}
			}
		}
	}

	void fill_aabb(WorldPos minp, WorldPos maxp, std::uint16_t cid)
	{
		const BlockPos b0 = world_to_block(minp);
		const BlockPos b1 = world_to_block(maxp);
		for (int bz = b0.z; bz <= b1.z; ++bz) {
			for (int by = b0.y; by <= b1.y; ++by) {
				for (int bx = b0.x; bx <= b1.x; ++bx) {
					const BlockPos bp {
						static_cast<MapInt>(bx),
						static_cast<MapInt>(by),
						static_cast<MapInt>(bz),
					};
					std::array<MapNode, kMapBlockNodes> nodes {};
					if (const auto it = blocks_.find(bp);
							it != blocks_.end()) {
						nodes = it->second->data();
					}
					const int x0 = bx * kMapBlockSize;
					const int y0 = by * kMapBlockSize;
					const int z0 = bz * kMapBlockSize;
					for (int lz = 0; lz < kMapBlockSize; ++lz) {
						const int z = z0 + lz;
						if (z < minp.z || z > maxp.z) {
							continue;
						}
						for (int ly = 0; ly < kMapBlockSize; ++ly) {
							const int y = y0 + ly;
							if (y < minp.y || y > maxp.y) {
								continue;
							}
							for (int lx = 0; lx < kMapBlockSize; ++lx) {
								const int x = x0 + lx;
								if (x < minp.x || x > maxp.x) {
									continue;
								}
								const std::size_t i = static_cast<std::size_t>(
									(lz * kMapBlockSize + ly)
									* kMapBlockSize + lx);
								nodes[i].param0 = cid;
							}
						}
					}
					blocks_[bp] = std::make_unique<MapBlock>(
						std::move(nodes));
				}
			}
		}
	}

	// Deterministic 1-voxel clutter. Skips y == 0 (ground) and keep_air
	// so dest stays in open space.
	void scatter(WorldPos minp, WorldPos maxp, WorldPos keep_air,
		std::uint32_t seed)
	{
		std::uint32_t rng = seed;
		auto next = [&rng]() {
			rng = rng * 1664525u + 1013904223u;
			return rng;
		};
		const BlockPos b0 = world_to_block(minp);
		const BlockPos b1 = world_to_block(maxp);
		for (int bz = b0.z; bz <= b1.z; ++bz) {
			for (int by = b0.y; by <= b1.y; ++by) {
				for (int bx = b0.x; bx <= b1.x; ++bx) {
					const BlockPos bp {
						static_cast<MapInt>(bx),
						static_cast<MapInt>(by),
						static_cast<MapInt>(bz),
					};
					std::array<MapNode, kMapBlockNodes> nodes {};
					if (const auto it = blocks_.find(bp);
							it != blocks_.end()) {
						nodes = it->second->data();
					}
					const int x0 = bx * kMapBlockSize;
					const int y0 = by * kMapBlockSize;
					const int z0 = bz * kMapBlockSize;
					for (int lz = 0; lz < kMapBlockSize; ++lz) {
						const int z = z0 + lz;
						if (z < minp.z || z > maxp.z) {
							continue;
						}
						for (int ly = 0; ly < kMapBlockSize; ++ly) {
							const int y = y0 + ly;
							if (y < minp.y || y > maxp.y || y == 0) {
								continue;
							}
							for (int lx = 0; lx < kMapBlockSize; ++lx) {
								const int x = x0 + lx;
								if (x < minp.x || x > maxp.x) {
									continue;
								}
								if (x == keep_air.x && y == keep_air.y
										&& z == keep_air.z) {
									continue;
								}
								const std::uint32_t r = next() % 100u;
								std::uint16_t cid = kAir;
								if (r < 2) {
									cid = kSolid;
								} else if (r < 3) {
									cid = kSlab;
								} else {
									continue;
								}
								const std::size_t i = static_cast<std::size_t>(
									(lz * kMapBlockSize + ly)
									* kMapBlockSize + lx);
								nodes[i].param0 = cid;
							}
						}
					}
					blocks_[bp] = std::make_unique<MapBlock>(
						std::move(nodes));
				}
			}
		}
	}

	void fill_count(WorldPos minp, WorldPos maxp, int n, std::uint16_t cid)
	{
		int left = n;
		const BlockPos b0 = world_to_block(minp);
		const BlockPos b1 = world_to_block(maxp);
		for (int bz = b0.z; bz <= b1.z && left > 0; ++bz) {
			for (int by = b0.y; by <= b1.y && left > 0; ++by) {
				for (int bx = b0.x; bx <= b1.x && left > 0; ++bx) {
					const BlockPos bp {
						static_cast<MapInt>(bx),
						static_cast<MapInt>(by),
						static_cast<MapInt>(bz),
					};
					std::array<MapNode, kMapBlockNodes> nodes {};
					if (const auto it = blocks_.find(bp);
							it != blocks_.end()) {
						nodes = it->second->data();
					}
					const int x0 = bx * kMapBlockSize;
					const int y0 = by * kMapBlockSize;
					const int z0 = bz * kMapBlockSize;
					for (int lz = 0; lz < kMapBlockSize && left > 0; ++lz) {
						const int z = z0 + lz;
						if (z < minp.z || z > maxp.z) {
							continue;
						}
						for (int ly = 0; ly < kMapBlockSize && left > 0;
								++ly) {
							const int y = y0 + ly;
							if (y < minp.y || y > maxp.y) {
								continue;
							}
							for (int lx = 0; lx < kMapBlockSize && left > 0;
									++lx) {
								const int x = x0 + lx;
								if (x < minp.x || x > maxp.x) {
									continue;
								}
								const std::size_t i = static_cast<std::size_t>(
									(lz * kMapBlockSize + ly)
									* kMapBlockSize + lx);
								nodes[i].param0 = cid;
								--left;
							}
						}
					}
					blocks_[bp] = std::make_unique<MapBlock>(
						std::move(nodes));
				}
			}
		}
	}

	std::uint16_t cid_at(WorldPos p) const
	{
		const MapBlock* blk = get(world_to_block(p));
		if (!blk) {
			return kSolid;
		}
		return blk->node(world_local(p.x), world_local(p.y),
			world_local(p.z)).param0;
	}

	void gather_cid(WorldPos minp, WorldPos maxp, std::uint16_t cid,
		std::vector<WorldPos>* out) const
	{
		const BlockPos b0 = world_to_block(minp);
		const BlockPos b1 = world_to_block(maxp);
		for (int bz = b0.z; bz <= b1.z; ++bz) {
			for (int by = b0.y; by <= b1.y; ++by) {
				for (int bx = b0.x; bx <= b1.x; ++bx) {
					const BlockPos bp {
						static_cast<MapInt>(bx),
						static_cast<MapInt>(by),
						static_cast<MapInt>(bz),
					};
					const auto it = blocks_.find(bp);
					if (it == blocks_.end()) {
						continue;
					}
					const auto& nodes = it->second->data();
					const int x0 = bx * kMapBlockSize;
					const int y0 = by * kMapBlockSize;
					const int z0 = bz * kMapBlockSize;
					for (int lz = 0; lz < kMapBlockSize; ++lz) {
						const int z = z0 + lz;
						if (z < minp.z || z > maxp.z) {
							continue;
						}
						for (int ly = 0; ly < kMapBlockSize; ++ly) {
							const int y = y0 + ly;
							if (y < minp.y || y > maxp.y) {
								continue;
							}
							for (int lx = 0; lx < kMapBlockSize; ++lx) {
								const int x = x0 + lx;
								if (x < minp.x || x > maxp.x) {
									continue;
								}
								const std::size_t i = static_cast<std::size_t>(
									(lz * kMapBlockSize + ly)
									* kMapBlockSize + lx);
								if (nodes[i].param0 == cid) {
									out->push_back(P(x, y, z));
								}
							}
						}
					}
				}
			}
		}
	}

private:
	std::unordered_map<BlockPos, std::unique_ptr<MapBlock>, BlockPosHash>
		blocks_;
	std::unordered_map<BlockPos, std::shared_ptr<const MapBlockExtra>,
		BlockPosHash> extras_;
};

std::vector<WorldPos> grid(int x0, int x1, int y0, int y1, int z0, int z1)
{
	std::vector<WorldPos> s;
	s.reserve(static_cast<std::size_t>(
		(x1 - x0 + 1) * (y1 - y0 + 1) * (z1 - z0 + 1)));
	for (int z = z0; z <= z1; ++z) {
		for (int y = y0; y <= y1; ++y) {
			for (int x = x0; x <= x1; ++x) {
				s.push_back(P(x, y, z));
			}
		}
	}
	return s;
}

struct Timed {
	double min_ms = 0;
	double med_ms = 0;
	std::size_t vis_n = 0;
	std::vector<char> vis;
};

Timed bench(World& world, const std::vector<WorldPos>& sources, Vec3f dest,
	OccupancyGrid grid, int warmup, int repeats)
{
	auto get = [&world](BlockPos bp) { return world.snap(bp); };
	std::vector<char> vis;
	for (int i = 0; i < warmup; ++i) {
		ray_clear_many(sources, dest, get, Occ {}, &vis, grid);
	}
	std::vector<double> ms;
	ms.reserve(static_cast<std::size_t>(repeats));
	for (int i = 0; i < repeats; ++i) {
		const auto t0 = std::chrono::steady_clock::now();
		ray_clear_many(sources, dest, get, Occ {}, &vis, grid);
		const auto t1 = std::chrono::steady_clock::now();
		const auto ns = std::chrono::duration_cast<
			std::chrono::nanoseconds>(t1 - t0).count();
		ms.push_back(static_cast<double>(ns) / 1e6);
	}
	Timed out;
	out.vis = vis;
	out.vis_n = 0;
	for (char c : vis) {
		out.vis_n += static_cast<std::size_t>(c != 0);
	}
	std::sort(ms.begin(), ms.end());
	out.min_ms = ms.front();
	out.med_ms = ms[ms.size() / 2];
	return out;
}

void print_row(const char* scenario, const char* backend, std::size_t rays,
	const Timed& t)
{
	const double rps = t.med_ms > 0.0
		? static_cast<double>(rays) * 1000.0 / t.med_ms
		: 0.0;
	std::printf("%-16s %-8s %8zu %8zu %8.3f %8.3f %10.0f\n",
		scenario, backend, rays, t.vis_n, t.min_ms, t.med_ms, rps);
}

void print_speedup(const char* scenario, const Timed& occ, const Timed& grid)
{
	const auto ratio = [](double a, double b) {
		return b > 0.0 ? a / b : 0.0;
	};
	std::printf("%-16s %-8s %8s %8s %8.2fx %8.2fx %10s\n",
		scenario, "speedup", "", "",
		ratio(occ.min_ms, grid.min_ms),
		ratio(occ.med_ms, grid.med_ms), "");
}

std::string cpu_model()
{
	std::ifstream in("/proc/cpuinfo");
	std::string line;
	while (std::getline(in, line)) {
		if (!line.starts_with("model name")) {
			continue;
		}
		const auto colon = line.find(':');
		if (colon == std::string::npos) {
			continue;
		}
		std::string s = line.substr(colon + 1);
		while (!s.empty() && s.front() == ' ') {
			s.erase(s.begin());
		}
		return s;
	}
	return "unknown";
}

struct Scenario {
	std::string name;
	World world;
	std::vector<WorldPos> sources;
	Vec3f dest {};
};

Scenario make_air(int scale, int dest_x)
{
	const int z1 = 15 + (scale - 1) * 16;
	Scenario s;
	s.name = dest_x >= 128 ? "air_far" : "air_near";
	s.world.fill_blocks(world_to_block(P(0, 0, 0)),
		world_to_block(P(dest_x, 15, z1)), kAir);
	s.sources = grid(0, 15, 0, 15, 0, z1);
	s.dest = Vec3f {
		static_cast<float>(dest_x), 8.f, 8.f,
	};
	return s;
}

Scenario make_half_wall(int scale)
{
	const int z1 = 15 + (scale - 1) * 16;
	Scenario s;
	s.name = "half_wall";
	s.world.fill_blocks(world_to_block(P(0, 0, 0)),
		world_to_block(P(64, 15, z1)), kAir);
	s.world.fill_aabb(P(32, 8, 0), P(32, 15, z1), kSolid);
	s.sources = grid(0, 15, 0, 15, 0, z1);
	s.dest = Vec3f { 64.f, 8.f, 8.f };
	return s;
}

Scenario make_full_wall(int scale)
{
	const int z1 = 15 + (scale - 1) * 16;
	Scenario s;
	s.name = "full_wall";
	s.world.fill_blocks(world_to_block(P(0, 0, 0)),
		world_to_block(P(64, 15, z1)), kAir);
	s.world.fill_aabb(P(32, 0, 0), P(32, 15, z1), kSolid);
	s.sources = grid(0, 15, 0, 15, 0, z1);
	s.dest = Vec3f { 64.f, 8.f, 8.f };
	return s;
}

Scenario make_slabs(int scale)
{
	const int z1 = 15 + (scale - 1) * 16;
	Scenario s;
	s.name = "slabs_over";
	s.world.fill_blocks(world_to_block(P(0, 0, 0)),
		world_to_block(P(64, 15, z1)), kAir);
	s.world.fill_aabb(P(32, 0, 0), P(32, 15, z1), kSlab);
	s.sources = grid(0, 15, 0, 15, 0, z1);
	s.dest = Vec3f { 64.f, 0.25f, 8.f };
	return s;
}

Scenario make_two_sides(int scale)
{
	const int z1 = 15 + (scale - 1) * 16;
	Scenario s;
	s.name = "two_sides";
	s.world.fill_blocks(world_to_block(P(0, 0, 0)),
		world_to_block(P(80, 15, z1)), kAir);
	s.sources = grid(0, 15, 0, 15, 0, z1);
	auto other = grid(64, 79, 0, 15, 0, z1);
	s.sources.insert(s.sources.end(), other.begin(), other.end());
	s.dest = Vec3f { 40.f, 8.f, 8.f };
	return s;
}

// 8×3×8 mapblocks (grows in +z with scale). Ground floor, hollow
// buildings with doors and roofs, open streets, and a fixed-seed
// scatter of solids and slabs. Sources stand on the ground (plus a
// sparse upper layer) and look inward so rays cross several mapblocks.
Scenario make_large_mixed(int scale)
{
	const int x1 = 127;
	const int y1 = 47;
	const int z1 = 127 + (scale - 1) * kMapBlockSize;
	Scenario s;
	s.name = "large_mixed";
	s.world.fill_blocks(world_to_block(P(0, 0, 0)),
		world_to_block(P(x1, y1, z1)), kAir);
	s.world.fill_aabb(P(0, 0, 0), P(x1, 0, z1), kSolid);
	const WorldPos dest_node = P(64, 8, 64);
	auto building = [&](int x0, int z0, int x1b, int z1b, int top) {
		s.world.fill_aabb(P(x0, 1, z0), P(x1b, top, z0), kSolid);
		s.world.fill_aabb(P(x0, 1, z1b), P(x1b, top, z1b), kSolid);
		s.world.fill_aabb(P(x0, 1, z0), P(x0, top, z1b), kSolid);
		s.world.fill_aabb(P(x1b, 1, z0), P(x1b, top, z1b), kSolid);
		s.world.fill_aabb(P(x0, top, z0), P(x1b, top, z1b), kSolid);
		const int zd = z0 + 2;
		if (zd + 1 <= z1b) {
			s.world.fill_aabb(P(x0, 1, zd), P(x0, 3, zd + 1), kAir);
		}
	};
	building(8, 8, 24, 24, 8);
	building(40, 8, 56, 28, 10);
	building(80, 12, 108, 36, 14);
	building(8, 48, 32, 72, 8);
	building(88, 48, 116, 80, 12);
	building(16, 88, 48, 116, 9);
	building(56, 96, 80, 120, 22);
	building(96, 96, 120, 120, 8);
	s.world.fill_aabb(P(60, 16, 100), P(76, 16, 116), kSolid);
	s.world.scatter(P(0, 0, 0), P(x1, y1, z1), dest_node, 1u);
	s.world.fill_aabb(dest_node, dest_node, kAir);
	s.sources.reserve(static_cast<std::size_t>(
		(x1 / 2 + 1) * (z1 / 2 + 1) + (x1 / 4 + 1) * (z1 / 4 + 1)));
	for (int z = 0; z <= z1; z += 2) {
		for (int x = 0; x <= x1; x += 2) {
			s.sources.push_back(P(x, 1, z));
		}
	}
	for (int z = 0; z <= z1; z += 4) {
		for (int x = 0; x <= x1; x += 4) {
			s.sources.push_back(P(x, 17, z));
		}
	}
	s.dest = Vec3f { 64.f, 8.25f, 64.f };
	return s;
}

// Player-centered AABB of radius 8. Dest sits on a mapblock corner so
// the box crosses 1–2 block boundaries (find_visible_from lava check).
constexpr int kPx = 16;
constexpr int kPy = 8;
constexpr int kPz = 16;
constexpr int kLavaR = 8;

Scenario lava_base()
{
	Scenario s;
	s.world.fill_blocks(world_to_block(P(0, 0, 0)),
		world_to_block(P(31, 31, 31)), kAir);
	s.dest = Vec3f {
		static_cast<float>(kPx),
		static_cast<float>(kPy) + 0.6f,
		static_cast<float>(kPz),
	};
	return s;
}

WorldPos lava_min()
{
	return P(kPx - kLavaR, kPy - kLavaR, kPz - kLavaR);
}

WorldPos lava_max()
{
	return P(kPx + kLavaR, kPy + kLavaR, kPz + kLavaR);
}

Scenario lava_from_fill(const char* name, WorldPos amin, WorldPos amax)
{
	Scenario s = lava_base();
	s.name = name;
	s.world.fill_aabb(amin, amax, kSolid);
	s.world.gather_cid(lava_min(), lava_max(), kSolid, &s.sources);
	return s;
}

Scenario make_lava_spot()
{
	return lava_from_fill("lava_spot", P(10, 1, 10), P(12, 2, 11));
}

Scenario make_lava_river()
{
	return lava_from_fill("lava_river", P(8, 1, 15), P(24, 2, 17));
}

Scenario make_lava_ocean()
{
	return lava_from_fill("lava_ocean", P(8, 0, 8), P(24, 4, 24));
}

Scenario make_lava_fall()
{
	return lava_from_fill("lava_fall", P(22, 0, 16), P(23, 16, 17));
}

Scenario make_n_air(int n)
{
	Scenario s = lava_base();
	s.name = "air_n" + std::to_string(n);
	s.sources = grid(kPx - kLavaR, kPx + kLavaR, 1, kPy + kLavaR,
		kPz - kLavaR, kPz + kLavaR);
	if (static_cast<int>(s.sources.size()) > n) {
		s.sources.resize(static_cast<std::size_t>(n));
	}
	return s;
}

Scenario make_n_lava(int n)
{
	Scenario s = lava_base();
	s.name = "lava_n" + std::to_string(n);
	s.world.fill_count(P(10, 1, 10), lava_max(), n, kSolid);
	s.world.gather_cid(lava_min(), lava_max(), kSolid, &s.sources);
	return s;
}

// n sources in one mapblock, dest 64 nodes away (long coherent beam).
Scenario make_n_beam(int n)
{
	Scenario s = make_air(1, 64);
	s.name = "beam_n" + std::to_string(n);
	if (static_cast<int>(s.sources.size()) > n) {
		s.sources.resize(static_cast<std::size_t>(n));
	}
	return s;
}

struct PairScene {
	std::string name;
	World world;
	std::vector<Vec3f> orig;
	std::vector<Vec3f> dest;
};

Timed bench_pairs(World& world, const std::vector<Vec3f>& orig,
	const std::vector<Vec3f>& dest, bool nested, int warmup, int repeats)
{
	auto get = [&world](BlockPos bp) { return world.snap(bp); };
	const std::size_t n = orig.size();
	std::vector<char> vis(n, 0);
	auto run = [&]() {
		for (std::size_t i = 0; i < n; ++i) {
			const bool ok = nested
				? ray_clear_nested(orig[i], dest[i], nullptr, get, Occ {})
				: ray_clear_grid(orig[i], dest[i], nullptr, get, Occ {});
			vis[i] = static_cast<char>(ok ? 1 : 0);
		}
	};
	for (int i = 0; i < warmup; ++i) {
		run();
	}
	std::vector<double> ms;
	ms.reserve(static_cast<std::size_t>(repeats));
	for (int i = 0; i < repeats; ++i) {
		const auto t0 = std::chrono::steady_clock::now();
		run();
		const auto t1 = std::chrono::steady_clock::now();
		const auto ns = std::chrono::duration_cast<
			std::chrono::nanoseconds>(t1 - t0).count();
		ms.push_back(static_cast<double>(ns) / 1e6);
	}
	Timed out;
	out.vis = vis;
	out.vis_n = 0;
	for (char c : vis) {
		out.vis_n += static_cast<std::size_t>(c != 0);
	}
	std::sort(ms.begin(), ms.end());
	out.min_ms = ms.front();
	out.med_ms = ms[ms.size() / 2];
	return out;
}

void sample_air_pairs(World& world, WorldPos minp, WorldPos maxp, int n,
	int min_sep, std::uint32_t seed, std::vector<Vec3f>* orig,
	std::vector<Vec3f>* dest)
{
	boost::random::minstd_rand rng(seed);
	boost::random::uniform_int_distribution<int> dx(minp.x, maxp.x);
	boost::random::uniform_int_distribution<int> dy(minp.y, maxp.y);
	boost::random::uniform_int_distribution<int> dz(minp.z, maxp.z);
	auto air_pos = [&]() {
		for (int tries = 0; tries < 10000; ++tries) {
			const WorldPos p {
				static_cast<MapInt>(dx(rng)),
				static_cast<MapInt>(dy(rng)),
				static_cast<MapInt>(dz(rng)),
			};
			if (world.cid_at(p) == kAir) {
				return p;
			}
		}
		return minp;
	};
	orig->clear();
	dest->clear();
	orig->reserve(static_cast<std::size_t>(n));
	dest->reserve(static_cast<std::size_t>(n));
	const int min2 = min_sep * min_sep;
	for (int i = 0; i < n; ++i) {
		WorldPos a = air_pos();
		WorldPos b = air_pos();
		for (int tries = 0; tries < 10000; ++tries) {
			const int ddx = static_cast<int>(b.x) - static_cast<int>(a.x);
			const int ddy = static_cast<int>(b.y) - static_cast<int>(a.y);
			const int ddz = static_cast<int>(b.z) - static_cast<int>(a.z);
			if (ddx * ddx + ddy * ddy + ddz * ddz >= min2) {
				break;
			}
			b = air_pos();
		}
		orig->push_back(node_center(a.x, a.y, a.z));
		dest->push_back(node_center(b.x, b.y, b.z));
	}
}

PairScene make_independent_air(int scale)
{
	const int x1 = 127;
	const int y1 = 47;
	const int z1 = 127 + (scale - 1) * kMapBlockSize;
	PairScene s;
	s.name = "indep_air";
	s.world.fill_blocks(world_to_block(P(0, 1, 0)),
		world_to_block(P(x1, y1, z1)), kAir);
	sample_air_pairs(s.world, P(0, 1, 0), P(x1, y1, z1), 4096, 64, 1u,
		&s.orig, &s.dest);
	return s;
}

PairScene make_independent_mixed(int scale)
{
	const int x1 = 127;
	const int y1 = 47;
	const int z1 = 127 + (scale - 1) * kMapBlockSize;
	PairScene s;
	s.name = "indep_mixed";
	s.world.fill_blocks(world_to_block(P(0, 0, 0)),
		world_to_block(P(x1, y1, z1)), kAir);
	s.world.fill_aabb(P(0, 0, 0), P(x1, 0, z1), kSolid);
	auto building = [&](int x0, int z0, int x1b, int z1b, int top) {
		s.world.fill_aabb(P(x0, 1, z0), P(x1b, top, z0), kSolid);
		s.world.fill_aabb(P(x0, 1, z1b), P(x1b, top, z1b), kSolid);
		s.world.fill_aabb(P(x0, 1, z0), P(x0, top, z1b), kSolid);
		s.world.fill_aabb(P(x1b, 1, z0), P(x1b, top, z1b), kSolid);
		s.world.fill_aabb(P(x0, top, z0), P(x1b, top, z1b), kSlab);
		const int zd = z0 + 2;
		if (zd + 1 <= z1b) {
			s.world.fill_aabb(P(x0, 1, zd), P(x0, 3, zd + 1), kAir);
		}
	};
	building(8, 8, 24, 24, 8);
	building(40, 8, 56, 28, 10);
	building(80, 12, 108, 36, 14);
	building(8, 48, 32, 72, 8);
	building(88, 48, 116, 80, 12);
	building(16, 88, 48, 116, 9);
	building(56, 96, 80, 120, 22);
	building(96, 96, 120, 120, 8);
	s.world.fill_aabb(P(32, 1, 0), P(32, 12, z1), kSolid);
	s.world.fill_aabb(P(64, 1, 16), P(96, 8, 16), kSolid);
	s.world.scatter(P(0, 0, 0), P(x1, y1, z1), P(64, 8, 64), 1u);
	sample_air_pairs(s.world, P(0, 1, 0), P(x1, y1, z1), 4096, 32, 2u,
		&s.orig, &s.dest);
	return s;
}

void usage()
{
	std::fprintf(stderr,
		"Usage: raycast_perf [--repeats N] [--warmup N] [--scale N] [--indep]\n"
		"  --repeats   timed iterations per backend (default 40)\n"
		"  --warmup    untimed iterations first (default 5)\n"
		"  --scale     extra source mapblocks along +z (default 1)\n"
		"  --indep     only independent origin-dest nested A/B\n");
}

} // namespace

int main(int argc, char** argv)
{
	int repeats = 40;
	int warmup = 5;
	int scale = 1;
	bool indep_only = false;
	for (int i = 1; i < argc; ++i) {
		const char* a = argv[i];
		auto need = [&](int* dst) {
			if (i + 1 >= argc) {
				usage();
				std::exit(2);
			}
			*dst = std::atoi(argv[++i]);
		};
		if (std::strcmp(a, "--repeats") == 0) {
			need(&repeats);
		} else if (std::strcmp(a, "--warmup") == 0) {
			need(&warmup);
		} else if (std::strcmp(a, "--scale") == 0) {
			need(&scale);
		} else if (std::strcmp(a, "--indep") == 0) {
			indep_only = true;
		} else if (std::strcmp(a, "-h") == 0 || std::strcmp(a, "--help") == 0) {
			usage();
			return 0;
		} else {
			std::fprintf(stderr, "unknown argument: %s\n", a);
			usage();
			return 2;
		}
	}
	if (repeats < 1 || warmup < 0 || scale < 1) {
		std::fprintf(stderr, "repeats >= 1, warmup >= 0, scale >= 1\n");
		return 2;
	}

	std::printf("cpu: %s\n", cpu_model().c_str());
	std::printf("repeats: %d  warmup: %d  scale: %d\n\n", repeats, warmup,
		scale);
	std::printf("Extra occupancy is prebuilt; occ ignores it. "
		"speedup > 1 means grid is faster (occ_ms / grid_ms); "
		"rays/s uses median. indep_* A/Bs node Extra DDA vs nested.\n\n");
	std::printf("%-16s %-8s %8s %8s %8s %8s %10s\n",
		"scenario", "backend", "rays", "vis", "min_ms", "med_ms", "rays/s");

	int rc = 0;
	auto run_one = [&](Scenario sc) {
		const char* name = sc.name.c_str();
		const std::size_t rays = sc.sources.size();
		sc.world.install_occupancy();
		const Timed occ = bench(sc.world, sc.sources, sc.dest,
			OccupancyGrid::Off, warmup, repeats);
		print_row(name, "occ", rays, occ);
		const Timed grid = bench(sc.world, sc.sources, sc.dest,
			OccupancyGrid::On, warmup, repeats);
		print_row(name, "grid", rays, grid);
		if (grid.vis != occ.vis) {
			std::fprintf(stderr,
				"error: %s vis mismatch occ=%zu grid=%zu\n",
				name, occ.vis_n, grid.vis_n);
			rc = 1;
			return;
		}
		print_speedup(name, occ, grid);
	};

	if (!indep_only) {
	run_one(make_air(scale, 64));
	run_one(make_air(scale, 128));
	run_one(make_half_wall(scale));
	run_one(make_full_wall(scale));
	run_one(make_slabs(scale));
	run_one(make_two_sides(scale));
	run_one(make_large_mixed(scale));
	run_one(make_lava_spot());
	run_one(make_lava_river());
	run_one(make_lava_ocean());
	run_one(make_lava_fall());
	const int ns[] = { 32, 64, 128, 256, 512, 1024, 2048 };
	for (int n : ns) {
		run_one(make_n_air(n));
		run_one(make_n_lava(n));
		run_one(make_n_beam(n));
	}
	}

	std::printf("\nIndependent origin-dest pairs (not many-to-one). "
		"speedup > 1 means nested is faster (grid_ms / nested_ms)\n\n");
	auto run_pairs = [&](PairScene sc) {
		const char* name = sc.name.c_str();
		const std::size_t rays = sc.orig.size();
		sc.world.install_occupancy();
		const Timed grid = bench_pairs(sc.world, sc.orig, sc.dest, false,
			warmup, repeats);
		print_row(name, "grid", rays, grid);
		const Timed nested = bench_pairs(sc.world, sc.orig, sc.dest, true,
			warmup, repeats);
		print_row(name, "nested", rays, nested);
		if (nested.vis != grid.vis) {
			std::fprintf(stderr,
				"error: %s vis mismatch grid=%zu nested=%zu\n",
				name, grid.vis_n, nested.vis_n);
			for (std::size_t i = 0; i < grid.vis.size(); ++i) {
				if (grid.vis[i] == nested.vis[i]) {
					continue;
				}
				std::fprintf(stderr,
					"  ray %zu grid=%d nested=%d orig=(%.4f,%.4f,%.4f) "
					"dest=(%.4f,%.4f,%.4f)\n",
					i, static_cast<int>(grid.vis[i]),
					static_cast<int>(nested.vis[i]),
					sc.orig[i].x, sc.orig[i].y, sc.orig[i].z,
					sc.dest[i].x, sc.dest[i].y, sc.dest[i].z);
				break;
			}
			rc = 1;
			return;
		}
		print_speedup(name, grid, nested);
	};
	run_pairs(make_independent_air(scale));
	run_pairs(make_independent_mixed(scale));
	return rc;
}
