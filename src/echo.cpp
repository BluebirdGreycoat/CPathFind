// PoC echo job. Work runs on the worker thread and must not call lua_*.
// to_lua runs on the server thread from poll_results and fills an existing table.
// Copy this pair when adding a real job: register_* owns lua_pushcfunction /
// lua_setfield; luaopen_cpathfind only calls that register function. Keep the
// why/what/how on the two-flag park split with the work() that sets both.

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

#include "echo.hpp"
#include "worker.hpp"
#include "macro_common.hpp"

#include <chrono>
#include <memory>
#include <thread>
#include <utility>
#include <string>

namespace cpp {
namespace {

constexpr auto kEchoWork = std::chrono::seconds(3);
constexpr int kEchoParks = 3;

struct EchoParams {
	std::string player;
	std::string text;
	int suspends = 0;
};

struct EchoResult {
	std::string player;
	std::string text;
	int suspends = 0;
	bool suspended = false;
};

struct EchoResume {};

void echo_to_lua(lua_State* L, EchoResult& r)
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

JobReturn echo_post(EchoParams& p, bool park)
{
	auto out = std::make_unique<EchoResult>();
	out->player = p.player;
	out->text = p.text;
	out->suspends = p.suspends;
	out->suspended = park;
	WorkerManager::instance().post_result(std::move(out), echo_to_lua);
	return {.suspend = park};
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
// How: Copy params into a result (do not move: the JobItem still owns them).
// On each park, suspended=true then return {suspend=true}. On the final run,
// suspended=false and return {}. echo_post keeps those two in lockstep.
JobReturn echo_work(EchoParams& p, EchoResume*, JobId)
{
	std::this_thread::sleep_for(kEchoWork);
	++p.suspends;
	return echo_post(p, p.suspends <= kEchoParks);
}

PostStatus post_echo(std::string text, std::string player)
{
	auto params = std::make_unique<EchoParams>();
	params->text = std::move(text);
	params->player = std::move(player);
	return WorkerManager::instance().post_job(std::move(params), echo_work);
}

PostStatus resume_echo(JobId id)
{
	return WorkerManager::instance().resume_job(id, std::make_unique<EchoResume>());
}

} // namespace

extern "C" {

static int l_post_echo(lua_State* L)
{
	CPATHFIND_LIBRARY_CHECK(L);

	size_t text_len = 0;
	size_t player_len = 0;
	const char* text = luaL_checklstring(L, 1, &text_len);
	const char* player = luaL_checklstring(L, 2, &player_len);

	const PostStatus st = post_echo(
		std::string(text, text_len), std::string(player, player_len));
	if (!st.success) {
		lua_pushnil(L);
		lua_pushliteral(L, LERR_FAILED_TO_QUEUE);
		return 2;
	}
	lua_pushnumber(L, static_cast<lua_Number>(st.job_id));
	return 1;
}

static int l_resume_echo(lua_State* L)
{
	CPATHFIND_LIBRARY_CHECK(L);

	const JobId id = static_cast<JobId>(luaL_checknumber(L, 1));
	const PostStatus st = resume_echo(id);
	if (!st.success) {
		lua_pushnil(L);
		lua_pushliteral(L, LERR_FAILED_TO_RESUME);
		return 2;
	}
	lua_pushnumber(L, static_cast<lua_Number>(st.job_id));
	return 1;
}

} // extern "C"

void register_echo(lua_State* L)
{
	lua_pushcfunction(L, l_post_echo);
	lua_setfield(L, -2, "post_echo");
	lua_pushcfunction(L, l_resume_echo);
	lua_setfield(L, -2, "resume_echo");
}

} // namespace cpp
