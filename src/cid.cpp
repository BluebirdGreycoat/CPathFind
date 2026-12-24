// CID tables. Lua bindings run on the server thread; getters are for
// worker threads. register_* owns lua_pushcfunction / lua_setfield;
// luaopen_cpathfind only calls that register function.

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

#include "cid.hpp"
#include "l_utils.hpp"
#include "lua_errors.hpp"

#include <algorithm>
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
// (MapNode.param0). names_, groups_, shape_id_, and paramtype2_ use the
// same index. Interned collision shapes sit beside that, not on flags_.
// loaded_ is the publication flag. get() returns 0 until load()
// succeeds; a second load() is rejected until reset().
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
	by_name_.clear();
	group_by_name_.clear();
	flags_ = src.flags;
	names_ = std::move(src.names);
	groups_ = std::move(src.groups);
	group_intern_ = std::move(src.group_intern);
	shape_id_ = src.shape_id;
	paramtype2_ = src.paramtype2;
	boxes_.assign(std::move(src.shapes));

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

// Session CID teardown.
//
// Why: Host Game can load a different game. Node defs must be rebuilt
// after worker join. Reloading while workers run would race the
// lock-free getters.
//
// What: Drop reverse-map views first, then zero tables, then
// loaded_=false so the next load() publishes again.
//
// How: by_name_ / group_by_name_ keys are string_views into names_ and
// group_intern_. Clear those maps before replacing storage.
// boxes_.assign restores the slot-0 regular sentinel. Getters
// acquire-load loaded_.
void CidLibrary::reset()
{
	by_name_.clear();
	group_by_name_.clear();
	flags_.fill(0);
	for (auto& name : names_) {
		name.clear();
	}
	for (auto& groups : groups_) {
		groups.clear();
	}
	group_intern_.clear();
	shape_id_.fill(0);
	paramtype2_.fill(0);
	boxes_.assign({});
	loaded_.store(false, std::memory_order_release);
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

CidCollision CidLibrary::collision(std::uint16_t cid) const
{
	if (!loaded_.load(std::memory_order_acquire)) {
		return {};
	}
	return CidCollision {
		shape_id_[cid],
		static_cast<ParamType2>(paramtype2_[cid]),
	};
}

const CidBoxShape& CidLibrary::shape(std::uint16_t shape_id) const
{
	static const CidBoxShape empty {};
	if (!loaded_.load(std::memory_order_acquire)) {
		return empty;
	}
	return boxes_.get(shape_id);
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

ParamType2 paramtype2_from_string(std::string_view s)
{
	if (s == "facedir") {
		return ParamType2::Facedir;
	}
	if (s == "wallmounted") {
		return ParamType2::Wallmounted;
	}
	if (s == "leveled") {
		return ParamType2::Leveled;
	}
	if (s == "4dir") {
		return ParamType2::FourDir;
	}
	if (s == "colorfacedir") {
		return ParamType2::ColoredFacedir;
	}
	if (s == "colorwallmounted") {
		return ParamType2::ColoredWallmounted;
	}
	if (s == "color4dir") {
		return ParamType2::Colored4Dir;
	}
	if (s == "full") {
		return ParamType2::Full;
	}
	if (s == "flowingliquid") {
		return ParamType2::FlowingLiquid;
	}
	if (s == "degrotate") {
		return ParamType2::Degrotate;
	}
	if (s == "meshoptions") {
		return ParamType2::MeshOptions;
	}
	if (s == "color") {
		return ParamType2::Color;
	}
	if (s == "glasslikeliquidlevel") {
		return ParamType2::GlasslikeLiquidLevel;
	}
	if (s == "colordegrotate") {
		return ParamType2::ColoredDegrotate;
	}
	return ParamType2::None;
}

NodeBoxKind box_kind_from_string(std::string_view s)
{
	if (s == "fixed") {
		return NodeBoxKind::Fixed;
	}
	if (s == "wallmounted") {
		return NodeBoxKind::Wallmounted;
	}
	if (s == "leveled") {
		return NodeBoxKind::Leveled;
	}
	if (s == "connected") {
		return NodeBoxKind::Connected;
	}
	return NodeBoxKind::Regular;
}

bool read_aabb6(lua_State* L, int index, Aabb* out)
{
	index = lua::absindex(L, index);
	if (!lua_istable(L, index)) {
		return false;
	}
	float v[6];
	for (int i = 0; i < 6; ++i) {
		lua_rawgeti(L, index, i + 1);
		if (!lua_isnumber(L, -1)) {
			lua_pop(L, 1);
			return false;
		}
		v[i] = static_cast<float>(lua_tonumber(L, -1));
		lua_pop(L, 1);
	}
	*out = aabb_repaired(Aabb {
		Vec3f { v[0], v[1], v[2] },
		Vec3f { v[3], v[4], v[5] },
	});
	return true;
}

bool read_aabb_list(lua_State* L, int index, CidBoxShape& shape, int k)
{
	index = lua::absindex(L, index);
	if (!lua_istable(L, index)) {
		return true;
	}
	lua_rawgeti(L, index, 1);
	const int first = lua_type(L, -1);
	lua_pop(L, 1);
	if (first == LUA_TNUMBER) {
		Aabb box {};
		if (!read_aabb6(L, index, &box)) {
			luaL_error(L, LERR_CID_INFO_BOX_MUST_BE_TABLE, k);
		}
		shape.boxes.push_back(box);
		return true;
	}
	const int n = static_cast<int>(lua_objlen(L, index));
	for (int i = 1; i <= n; ++i) {
		lua_rawgeti(L, index, i);
		Aabb box {};
		if (!read_aabb6(L, -1, &box)) {
			lua_pop(L, 1);
			luaL_error(L, LERR_CID_INFO_BOX_MUST_BE_TABLE, k);
		}
		shape.boxes.push_back(box);
		lua_pop(L, 1);
	}
	return true;
}

void maybe_read_named_aabb(lua_State* L, int table, const char* name,
	Aabb* out, int k)
{
	lua_getfield(L, table, name);
	if (lua_isnil(L, -1)) {
		lua_pop(L, 1);
		return;
	}
	if (!read_aabb6(L, -1, out)) {
		lua_pop(L, 1);
		luaL_error(L, LERR_CID_INFO_BOX_MUST_BE_TABLE, k);
	}
	lua_pop(L, 1);
}

void collision_from_subtable(lua_State* L, int index, int k, CidLoadData& src,
	std::size_t cid, CidBoxIntern& intern)
{
	lua_getfield(L, index, "paramtype2");
	if (!lua_isnil(L, -1)) {
		if (lua_type(L, -1) != LUA_TSTRING) {
			luaL_error(L, LERR_CID_INFO_PARAMTYPE2_MUST_BE_STRING, k);
		}
		std::size_t len = 0;
		const char* s = lua_tolstring(L, -1, &len);
		src.paramtype2[cid] = static_cast<std::uint8_t>(
			paramtype2_from_string(std::string_view(s, len)));
	}
	lua_pop(L, 1);

	lua_getfield(L, index, "leveled");
	std::uint8_t leveled = 0;
	if (lua_isnumber(L, -1)) {
		const lua_Number v = lua_tonumber(L, -1);
		if (v > 0) {
			leveled = static_cast<std::uint8_t>(
				std::min(v, static_cast<lua_Number>(127)));
		}
	}
	lua_pop(L, 1);

	lua_getfield(L, index, "collision");
	if (lua_isnil(L, -1)) {
		lua_pop(L, 1);
		return;
	}
	if (!lua_istable(L, -1)) {
		luaL_error(L, LERR_CID_INFO_COLLISION_MUST_BE_TABLE, k);
	}

	CidBoxShape shape {};
	shape.leveled = leveled;
	lua_getfield(L, -1, "type");
	if (lua_type(L, -1) == LUA_TSTRING) {
		std::size_t len = 0;
		const char* s = lua_tolstring(L, -1, &len);
		const std::string_view sv(s, len);
		if (sv != "regular" && sv != "fixed" && sv != "wallmounted"
				&& sv != "leveled" && sv != "connected") {
			luaL_error(L, LERR_CID_INFO_UNKNOWN_BOX_TYPE, k);
		}
		shape.type = box_kind_from_string(sv);
	}
	lua_pop(L, 1);

	lua_getfield(L, -1, "fixed");
	if (!lua_isnil(L, -1)) {
		read_aabb_list(L, -1, shape, k);
	}
	lua_pop(L, 1);

	maybe_read_named_aabb(L, -1, "wall_top", &shape.wall_top, k);
	maybe_read_named_aabb(L, -1, "wall_bottom", &shape.wall_bottom, k);
	maybe_read_named_aabb(L, -1, "wall_side", &shape.wall_side, k);
	lua_pop(L, 1);

	src.shape_id[cid] = intern.intern(shape);
}

} // namespace

extern "C" {

static int l_load_cid_info(lua_State* L)
{
	luaL_checktype(L, 1, LUA_TTABLE);

	auto src = std::make_unique<CidLoadData>();
	InternIndex intern_index;
	CidBoxIntern box_intern;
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
				collision_from_subtable(L, -1, static_cast<int>(k), *src, cid,
					box_intern);
				++applied;
			}
		}
		lua_pop(L, 1);
	}

	src->shapes = box_intern.release();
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
