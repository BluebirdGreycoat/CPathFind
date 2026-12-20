#pragma once

// Process-lifetime node-flag table, indexed by engine content id.
// Built once from Lua after mods load; workers only read.

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

struct lua_State;

namespace cpp {

constexpr std::size_t kCidCount = 65536;

enum CidFlag : std::uint8_t {
	kCidWalkable    = 1 << 0,
	kCidClimbable   = 1 << 1,
	kCidHurt        = 1 << 2,
	kCidDoor        = 1 << 3,
	kCidTrapdoor    = 1 << 4,
	kCidLiquid      = 1 << 5,
	// CidLibrary never sets this bit. Job-local use only.
	// This marks a node unusable: not walkable, not climbable, not bodyspace.
	kCidAvoid       = 1 << 6,
	// Can cut corners. Lua cid-info key "corner_entry".
	kCidCornerEntry = 1 << 7,
};

// This class is a Meyer Singleton.
class CidLibrary {
public:
	static CidLibrary& instance();

	// Server thread. Copies src then publishes. Returns false if already loaded.
	bool load(const std::array<std::uint8_t, kCidCount>& src);

	// Worker threads. Zero until load(); cid is MapNode.param0 (u16).
	std::uint8_t get(std::uint16_t cid) const;

	bool walkable(std::uint16_t cid) const
	{
		return (get(cid) & kCidWalkable) != 0;
	}
	bool climbable(std::uint16_t cid) const
	{
		return (get(cid) & kCidClimbable) != 0;
	}
	bool hurt(std::uint16_t cid) const
	{
		return (get(cid) & kCidHurt) != 0;
	}
	bool door(std::uint16_t cid) const
	{
		return (get(cid) & kCidDoor) != 0;
	}
	bool trapdoor(std::uint16_t cid) const
	{
		return (get(cid) & kCidTrapdoor) != 0;
	}
	bool liquid(std::uint16_t cid) const
	{
		return (get(cid) & kCidLiquid) != 0;
	}
	bool corner_entry(std::uint16_t cid) const
	{
		return (get(cid) & kCidCornerEntry) != 0;
	}

private:
	CidLibrary() = default;
	CidLibrary(const CidLibrary&) = delete;
	CidLibrary& operator=(const CidLibrary&) = delete;

	std::array<std::uint8_t, kCidCount> flags_ {};
	std::atomic<bool> loaded_ {false};
};

// Module table must be at stack top. Adds this package's Lua fields.
void register_cid(lua_State* L);

} // namespace cpp
