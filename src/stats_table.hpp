#pragma once

// Side-channel stats bag. Layers keep private counters and copy them
// into this table at post_result (worker thread, no lua_*). poll_results
// is the only to_lua.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

struct lua_State;

namespace cpp {

class StatsTable {
public:
	void set(const char* key, std::uint32_t value);
	void set(const char* key, std::string_view value);

	// Server-thread only (lua_*). Pushes one table.
	void to_lua(lua_State* L) const;

	template<typename Fn>
	void for_each_num(Fn&& fn) const
	{
		for (const Num& n : nums_) {
			fn(n.key, n.value);
		}
	}

private:
	struct Num {
		const char* key = nullptr;
		std::uint32_t value = 0;
	};
	struct Str {
		const char* key = nullptr;
		std::string value;
	};
	std::vector<Num> nums_;
	std::vector<Str> strs_;
};

void contribute_stats(void* owner, void (*fill)(void*, StatsTable&));
void withdraw_stats(void* owner);
void collect_stats(StatsTable& out);

// RAII register: fill_stats(*owner, table) via ADL while this scope lives.
template<typename T>
class StatsScope {
public:
	explicit StatsScope(T& o)
		: owner_(&o)
	{
		contribute_stats(&o, [](void* p, StatsTable& t) {
			fill_stats(*static_cast<T*>(p), t);
		});
	}

	~StatsScope()
	{
		withdraw_stats(owner_);
	}

	StatsScope(const StatsScope&) = delete;
	StatsScope& operator=(const StatsScope&) = delete;

private:
	T* owner_;
};

} // namespace cpp
