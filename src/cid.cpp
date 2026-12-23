// CID tables. Lua bindings run on the server thread; getters are for
// worker threads. register_* owns lua_pushcfunction / lua_setfield;
// luaopen_cpathfind only calls that register function.

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

#include "cid.hpp"
#include "l_utils.hpp"
#include "worker.hpp"
#include "macro_common.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace cpp {

CidLibrary& CidLibrary::instance()
{
	static CidLibrary lib;
	return lib;
}

// CID publication.
//
// Why: the server thread snapshots node defs once after mods load, then
// several workers read walkability on every A* hop, and names/groups
// when a job needs them. A mutex or hashmap on the flag path would
// dominate the search.
//
// What: flags_ is a dense 65536-byte table indexed by content id
// (MapNode.param0). names_ and groups_ use the same index. loaded_ is
// the publication flag. get() returns 0 until load() succeeds; a
// second load() is rejected.
//
// How: load() writes the arrays and rebuilds reverse maps from those
// arrays (string_views into names_ / group_intern_), then store(true,
// release). Getters acquire-load loaded_ before reading. After
// publication the tables are immutable, so workers never take a lock.
// Lua is the only writer and is single-threaded.
bool CidLibrary::load(CidLoadData&& src)
{
	if (loaded_.load(std::memory_order_acquire)) {
		return false;
	}
	flags_ = src.flags;
	names_ = std::move(src.names);
	groups_ = std::move(src.groups);
	group_intern_ = std::move(src.group_intern);

	by_name_.clear();
	for (std::size_t cid = 0; cid < kCidCount; ++cid) {
		if (!names_[cid].empty()) {
			by_name_.emplace(
				std::string_view(names_[cid].data(), names_[cid].size()),
				static_cast<std::uint16_t>(cid));
		}
	}

	group_by_name_.clear();
	for (std::size_t i = 0; i < group_intern_.size(); ++i) {
		group_by_name_.emplace(
			std::string_view(group_intern_[i]),
			static_cast<std::uint16_t>(i));
	}

	loaded_.store(true, std::memory_order_release);
	return true;
}

std::uint8_t CidLibrary::get(std::uint16_t cid) const
{
	if (!loaded_.load(std::memory_order_acquire)) {
		return 0;
	}
	return flags_[cid];
}

std::string_view CidLibrary::name(std::uint16_t cid) const
{
	if (!loaded_.load(std::memory_order_acquire)) {
		return {};
	}
	return {names_[cid].data(), names_[cid].size()};
}

std::optional<std::uint16_t> CidLibrary::cid_of(std::string_view name) const
{
	if (!loaded_.load(std::memory_order_acquire) || name.empty()) {
		return std::nullopt;
	}
	const auto it = by_name_.find(name);
	if (it == by_name_.end()) {
		return std::nullopt;
	}
	return it->second;
}

const CidGroups& CidLibrary::groups(std::uint16_t cid) const
{
	static const CidGroups empty {};
	if (!loaded_.load(std::memory_order_acquire)) {
		return empty;
	}
	return groups_[cid];
}

bool CidLibrary::in_group(std::uint16_t cid, std::string_view group) const
{
	if (!loaded_.load(std::memory_order_acquire)) {
		return false;
	}
	return groups_[cid].contains(group);
}

std::string_view CidGroups::operator[](std::size_t i) const
{
	if (i >= ids_.size()) {
		return {};
	}
	const auto& intern = CidLibrary::instance().group_intern_;
	const auto id = ids_[i];
	if (id >= intern.size()) {
		return {};
	}
	return intern[id];
}

bool CidGroups::contains(std::string_view groupname) const
{
	// First, get this group's ID.
	// CidGroups does not store names directly, only group IDs.
	const auto& lib = CidLibrary::instance();
	const auto it = lib.group_by_name_.find(groupname);
	if (it == lib.group_by_name_.end()) {
		return false;
	}
	const auto id = it->second;

	// Now that we have an ID, check if it appears in our ID list.
	// If it does, the current CID belongs to the named group.
	for (const auto x : ids_) {
		if (x == id) {
			return true;
		}
	}

	return false;
}

namespace {

struct CidStringHash {
	using is_transparent = void;
	std::size_t operator()(std::string_view s) const noexcept
	{
		return std::hash<std::string_view>{}(s);
	}
};

struct CidStringEq {
	using is_transparent = void;
	bool operator()(std::string_view a, std::string_view b) const noexcept
	{
		return a == b;
	}
};

using InternIndex = boost::unordered_flat_map<std::string, std::uint16_t,
	CidStringHash, CidStringEq>;

void set_flag(lua_State* L, int table, const char* name, std::uint8_t bit,
	std::uint8_t& bits)
{
	lua_getfield(L, table, name);
	if (lua_toboolean(L, -1)) {
		bits = static_cast<std::uint8_t>(bits | bit);
	}
	lua_pop(L, 1);
}

std::uint8_t flags_from_subtable(lua_State* L, int index)
{
	std::uint8_t bits = 0;
	set_flag(L, index, "walkable", kCidWalkable, bits);
	set_flag(L, index, "climbable", kCidClimbable, bits);
	set_flag(L, index, "hurt", kCidHurt, bits);
	set_flag(L, index, "door", kCidDoor, bits);
	set_flag(L, index, "trapdoor", kCidTrapdoor, bits);
	set_flag(L, index, "liquid", kCidLiquid, bits);
	set_flag(L, index, "corner_entry", kCidCornerEntry, bits);
	return bits;
}

std::uint16_t intern_group(InternIndex& index, std::vector<std::string>& intern,
	std::string_view name)
{
	const auto it = index.find(name);
	if (it != index.end()) {
		return it->second;
	}
	const auto id = static_cast<std::uint16_t>(intern.size());
	intern.emplace_back(name);
	index.emplace(intern.back(), id);
	return id;
}

// Subtable is at `index`. luaL_error on bad name/groups. `k` is the
// Lua 1-based key for error messages.
void meta_from_subtable(lua_State* L, int index, int k, CidLoadData& src,
	std::size_t cid, InternIndex& intern_index,
	boost::unordered_flat_map<std::string_view, std::uint16_t>& seen_names)
{
	lua_getfield(L, index, "name");
	if (lua_type(L, -1) != LUA_TSTRING) {
		luaL_error(L, LERR_CID_INFO_NAME_MUST_BE_STRING, k);
	}
	std::size_t len = 0;
	const char* s = lua_tolstring(L, -1, &len);
	src.names[cid].assign(s, len);
	if (len > 0) {
		const std::string_view sv(src.names[cid].data(),
			src.names[cid].size());
		const auto [it, inserted] = seen_names.emplace(sv,
			static_cast<std::uint16_t>(cid));
		if (!inserted) {
			luaL_error(L, LERR_CID_DUPLICATE_NAME, s);
		}
	}
	lua_pop(L, 1);

	lua_getfield(L, index, "groups");
	if (lua_isnil(L, -1)) {
		lua_pop(L, 1);
		return;
	}
	if (!lua_istable(L, -1)) {
		luaL_error(L, LERR_CID_INFO_GROUPS_MUST_BE_TABLE, k);
	}
	lua_pushnil(L);
	while (lua_next(L, -2) != 0) {
		if (lua_type(L, -2) == LUA_TSTRING
				&& lua_type(L, -1) == LUA_TNUMBER
				&& lua_tonumber(L, -1) > 0) {
			std::size_t glen = 0;
			const char* gs = lua_tolstring(L, -2, &glen);
			const auto id = intern_group(intern_index, src.group_intern,
				std::string_view(gs, glen));
			src.groups[cid].push_id(id);
		}
		lua_pop(L, 1);
	}
	lua_pop(L, 1);
}

} // namespace

extern "C" {

static int l_load_cid_info(lua_State* L)
{
	CPATHFIND_LIBRARY_CHECK(L);

	luaL_checktype(L, 1, LUA_TTABLE);

	auto src = std::make_unique<CidLoadData>();
	InternIndex intern_index;
	boost::unordered_flat_map<std::string_view, std::uint16_t> seen_names;
	int applied = 0;

	// Lua keys are content_id + 1 (arrays are 1-based; CID 0 is key 1).
	// Tables are indexed by the engine cid, so store at k - 1. Iterate
	// with lua_next: #/lua_objlen would truncate on holes in 0..124.
	lua_pushnil(L);
	while (lua_next(L, 1) != 0) {
		if (lua_type(L, -2) == LUA_TNUMBER) {
			const lua_Number n = lua_tonumber(L, -2);
			if (n >= 1 && n <= static_cast<lua_Number>(kCidCount)
					&& n == static_cast<lua_Number>(
						static_cast<lua_Integer>(n))) {
				const lua_Integer k = lua_tointeger(L, -2);
				if (!lua_istable(L, -1)) {
					return luaL_error(L, LERR_CID_INFO_MUST_BE_TABLE,
						static_cast<int>(k));
				}
				const auto cid = static_cast<std::size_t>(k - 1);
				src->flags[cid] = flags_from_subtable(L, -1);
				meta_from_subtable(L, -1, static_cast<int>(k), *src, cid,
					intern_index, seen_names);
				++applied;
			}
		}
		lua_pop(L, 1);
	}

	if (!CidLibrary::instance().load(std::move(*src))) {
		lua_pushnil(L);
		lua_pushliteral(L, LERR_CID_INFO_ALREADY_LOADED);
		return 2;
	}
	lua_pushnumber(L, static_cast<lua_Number>(applied));
	return 1;
}

} // extern "C"

void register_cid(lua_State* L)
{
	using namespace lua;
	set_cfunction(L, "load_cid_info", l_load_cid_info);
}

} // namespace cpp
