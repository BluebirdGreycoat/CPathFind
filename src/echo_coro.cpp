// Stackful-coroutine echo PoC. Work runs on the worker thread and must not
// call lua_*. to_lua runs on the server thread from poll_results and fills
// an existing table. register_* owns lua_pushcfunction / lua_setfield;
// luaopen_cpathfind only calls that register function. Keep the why/what/how
// on the two-flag park split with the work() that sets both.

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

#include "echo_coro.hpp"
#include "worker.hpp"
#include "macro_common.hpp"

#include <boost/coroutine2/coroutine.hpp>

#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace cpp {
namespace {

constexpr int kEchoParks = 3;

using coro_t = boost::coroutines2::coroutine<void>;

struct EchoCoroParams {
	std::string player;
	std::string text;
	std::optional<coro_t::push_type> coroutine;
};

struct EchoCoroResult {
	std::string player;
	std::string text;
	int suspends = 0;
	bool suspended = false;
};

struct EchoCoroResume {};

void echo_coro_to_lua(lua_State* L, EchoCoroResult& r)
{
	lua_pushlstring(L, r.player.data(), r.player.size());
	lua_setfield(L, -2, "player");
	lua_pushlstring(L, r.text.data(), r.text.size());
	lua_setfield(L, -2, "text");
	lua_pushnumber(L, static_cast<lua_Number>(r.suspends));
	lua_setfield(L, -2, "suspends");
	lua_pushboolean(L, r.suspended);
	lua_setfield(L, -2, "suspended");
}

void echo_coro_post(const std::string& player, const std::string& text,
	int suspends, bool park)
{
	auto out = std::make_unique<EchoCoroResult>();
	out->player = player;
	out->text = text;
	out->suspends = suspends;
	out->suspended = park;
	WorkerManager::instance().post_result(std::move(out), echo_coro_to_lua);
}

// The actual coroutine body.
void echo_coro_main(EchoCoroParams& self, coro_t::pull_type& yield)
{
	const std::string player = self.player;
	const std::string text = self.text;
	int suspends = 0;
	for (;;) {
		++suspends;
		const bool park = suspends <= kEchoParks;
		echo_coro_post(player, text, suspends, park);
		if (!park) {
			return;
		}
		yield();
	}
}

// Lua `suspended` vs WorkerManager JobReturn.suspend.
//
// Why: Lua must not learn park/resume from C++ internals or job type; the
// WorkerManager must not parse result payloads. post_result runs mid-work();
// JobReturn is the function's return, so neither layer can derive the other.
//
// What: post_result payloads carry Lua `suspended`; JobReturn.suspend tells
// the WorkerManager whether to park. They are independent channels, set in
// the same work() call.
//
// How: The coroutine posts with suspended=true then yield()s; work() returns
// {suspend=true} because the coroutine is still alive. On the final slice the
// coroutine posts suspended=false and returns; work() returns {}.
JobReturn echo_coro_job(EchoCoroParams& p, EchoCoroResume*, JobId)
{
	if (!p.coroutine) {
		// The params struct is a heap object and its address never dangles.
		// However, we must NOT capture any function locals by reference.
		// Emplace coroutine into the std::optional on first job initialization.
		p.coroutine.emplace([&p](coro_t::pull_type& source) {
			echo_coro_main(p, source);
		});
	}
	(*p.coroutine)(); // Run coroutine until finish or yield.
	bool done = !static_cast<bool>(*p.coroutine);
	return {.suspend = !done};
}

PostStatus post_echo_coro(std::string text, std::string player)
{
	auto params = std::make_unique<EchoCoroParams>();
	params->text = std::move(text);
	params->player = std::move(player);
	return WorkerManager::instance().post_job(std::move(params), echo_coro_job);
}

PostStatus resume_echo_coro(JobId id)
{
	return WorkerManager::instance().resume_job(
		id, std::make_unique<EchoCoroResume>());
}

} // namespace

extern "C" {

static int l_post_echo_coro(lua_State* L)
{
	CPATHFIND_LIBRARY_CHECK(L);

	size_t text_len = 0;
	size_t player_len = 0;
	const char* text = luaL_checklstring(L, 1, &text_len);
	const char* player = luaL_checklstring(L, 2, &player_len);

	const PostStatus st = post_echo_coro(
		std::string(text, text_len), std::string(player, player_len));
	if (!st.success) {
		lua_pushnil(L);
		lua_pushliteral(L, LERR_FAILED_TO_QUEUE);
		return 2;
	}
	lua_pushnumber(L, static_cast<lua_Number>(st.job_id));
	return 1;
}

static int l_resume_echo_coro(lua_State* L)
{
	CPATHFIND_LIBRARY_CHECK(L);

	const JobId id = static_cast<JobId>(luaL_checknumber(L, 1));
	const PostStatus st = resume_echo_coro(id);
	if (!st.success) {
		lua_pushnil(L);
		lua_pushliteral(L, LERR_FAILED_TO_RESUME);
		return 2;
	}
	lua_pushnumber(L, static_cast<lua_Number>(st.job_id));
	return 1;
}

} // extern "C"

void register_echo_coro(lua_State* L)
{
	lua_pushcfunction(L, l_post_echo_coro);
	lua_setfield(L, -2, "post_echo_coro");
	lua_pushcfunction(L, l_resume_echo_coro);
	lua_setfield(L, -2, "resume_echo_coro");
}

} // namespace cpp
