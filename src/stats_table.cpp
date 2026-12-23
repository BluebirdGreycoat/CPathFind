// StatsTable fill is worker-thread (no lua_*). to_lua is server-thread.

#include "stats_table.hpp"
#include "l_utils.hpp"

extern "C" {
#include <lua.h>
}

namespace cpp {
namespace {

struct StatsSource {
	void* owner = nullptr;
	void (*fill)(void*, StatsTable&) = nullptr;
};

thread_local std::vector<StatsSource> stats_sources_;

} // namespace

void StatsTable::set(const char* key, std::uint32_t value)
{
	nums_.push_back({key, value});
}

void StatsTable::set(const char* key, std::string_view value)
{
	Str s;
	s.key = key;
	s.value = value;
	strs_.push_back(std::move(s));
}

void StatsTable::to_lua(lua_State* L) const
{
	lua_createtable(L, 0, static_cast<int>(nums_.size() + strs_.size()));
	for (const Num& n : nums_) {
		set_number_field(L, n.key, static_cast<lua_Number>(n.value));
	}
	for (const Str& s : strs_) {
		lua_pushlstring(L, s.value.data(), s.value.size());
		lua_setfield(L, -2, s.key);
	}
}

void contribute_stats(void* owner, void (*fill)(void*, StatsTable&))
{
	stats_sources_.push_back({owner, fill});
}

void withdraw_stats(void* owner)
{
	if (stats_sources_.empty()) {
		return;
	}
	if (stats_sources_.back().owner == owner) {
		stats_sources_.pop_back();
	}
}

void collect_stats(StatsTable& out)
{
	for (const StatsSource& src : stats_sources_) {
		if (src.fill) {
			src.fill(src.owner, out);
		}
	}
}

} // namespace cpp
