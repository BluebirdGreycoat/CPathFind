#pragma once

// Process-lifetime node tables, indexed by engine content id.
// Built once from Lua after mods load; workers only read.
// flags_ is the pathfinder hot path. Names and groups live in
// parallel arrays with the same CID index.

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <boost/container/small_vector.hpp>
#include <boost/unordered/unordered_flat_map.hpp>

struct lua_State;

namespace cpp {

constexpr std::size_t kCidCount = 65536;
constexpr std::size_t kCidNameInline = 40;

// Nodename storage. Inline for the common case (<= 40 bytes); heap
// if longer. Luanti has no nodename length cap besides serializeString16
// (65535). Not null-terminated; use data()/size() or string_view.
struct CidName {
	void assign(const char* s, std::size_t n)
	{
		if (s == nullptr || n == 0) {
			chars_.clear();
			return;
		}
		chars_.assign(s, s + n);
	}

	void assign(std::string_view sv)
	{
		assign(sv.data(), sv.size());
	}

	const char* data() const
	{
		return chars_.data();
	}

	std::size_t size() const
	{
		return chars_.size();
	}

	bool empty() const
	{
		return chars_.empty();
	}

	void clear()
	{
		chars_.clear();
	}

	operator std::string_view() const
	{
		return {data(), size()};
	}

private:
	boost::container::small_vector<char, kCidNameInline> chars_{};
};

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

class CidLibrary;

// Intern-id list for one CID. Names resolve through CidLibrary.
class CidGroups {
public:
	// How many groups this CID belongs to (rating > 0 at load).
	std::size_t size() const
	{
		return ids_.size();
	}

	// Interned group name at i, or empty if i is out of range.
	std::string_view operator[](std::size_t i) const;
	// True if this CID is in `name` (intern lookup + scan of ids_).
	bool contains(std::string_view name) const;

	void push_id(std::uint16_t id)
	{
		ids_.push_back(id);
	}

private:
	friend class CidLibrary;
	boost::container::small_vector<std::uint16_t, 8> ids_{};
};

// Heap-allocate this (arrays are several MB). Do not put it on the stack.
struct CidLoadData {
	std::array<std::uint8_t, kCidCount> flags {};
	std::array<CidName, kCidCount> names {};
	std::array<CidGroups, kCidCount> groups {};
	std::vector<std::string> group_intern;
};

// This class is a Meyer Singleton.
class CidLibrary {
public:
	static CidLibrary& instance();

	// Server thread. Moves src, rebuilds reverse maps, then publishes.
	// Returns false if already loaded.
	bool load(CidLoadData&& src);

	// Worker threads. Raw flag byte from flags_[cid]. Zero until load()
	// and for unused CIDs. cid is MapNode.param0 (u16).
	std::uint8_t get(std::uint16_t cid) const;

	// Flag helpers. Each tests one bit of get(cid). False until load().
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

	// Registered node name for cid ("mod:node"). Empty until load()
	// and for unused CIDs. View is valid for process lifetime after load.
	std::string_view name(std::uint16_t cid) const;
	// Reverse of name(): engine cid for a registered nodename, or
	// nullopt if unknown / empty / not loaded.
	std::optional<std::uint16_t> cid_of(std::string_view name) const;
	// Group list for cid. Empty object until load() and for unused CIDs.
	const CidGroups& groups(std::uint16_t cid) const;
	// True if cid's def.groups had `group` with rating > 0.
	bool in_group(std::uint16_t cid, std::string_view group) const;

private:
	friend class CidGroups;
	CidLibrary() = default;
	CidLibrary(const CidLibrary&) = delete;
	CidLibrary& operator=(const CidLibrary&) = delete;

	std::array<std::uint8_t, kCidCount> flags_ {};
	std::array<CidName, kCidCount> names_ {};
	std::array<CidGroups, kCidCount> groups_ {};
	std::vector<std::string> group_intern_;
	boost::unordered_flat_map<std::string_view, std::uint16_t> by_name_;
	boost::unordered_flat_map<std::string_view, std::uint16_t> group_by_name_;
	std::atomic<bool> loaded_ {false};
};

// Module table must be at stack top. Adds this package's Lua fields.
void register_cid(lua_State* L);

} // namespace cpp
