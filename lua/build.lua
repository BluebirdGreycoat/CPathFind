-- Compile and load world/bin/cpathfind.so. Process-lifetime: replacing
-- the .so still needs a server restart.
--
-- Autobuild reads cpathfind.ENGINE_ROOT / BOOST_INCLUDE / BOOST_LIBDIR
-- from host minetest.conf and passes them as NAME=VALUE arguments.
-- build.sh exports those and overrides the process environment.
-- Worker pool size is cpathfind.THREAD_COUNT (default 2), read at initialize.
-- Map-cache unused-block age is cpathfind.MAPCACHE_TIMEOUT (default 1800
-- seconds), read at initialize.
-- Health log path is cpathfind.LOG_OUTPUT, read at initialize. Empty
-- means cpathfind.log beside the .so.

local BUILD_PATH_KEYS = {
	"ENGINE_ROOT",
	"BOOST_INCLUDE",
	"BOOST_LIBDIR",
}

local function build_path_args()
	local args = {}
	for _, name in ipairs(BUILD_PATH_KEYS) do
		local v = minetest.settings:get("cpathfind." .. name)
		if type(v) == "string" then
			v = v:match("^%s*(.-)%s*$")
			if v ~= "" then
				args[#args + 1] = name .. "=" .. v
			end
		end
	end
	return args
end

function cpathfind.run_build(secenv)
	local util = cpathfind.util
	local script = cpathfind.modpath .. DIR_DELIM .. "build.sh"
	local world = minetest.get_worldpath()
	local cmd = "bash " .. util.shell_quote(script) .. " " ..
		util.shell_quote(world)
	local overrides = build_path_args()
	if #overrides > 0 then
		minetest.log("action", "[cpathfind] minetest.conf build paths: " ..
			table.concat(overrides, " "))
		for _, assign in ipairs(overrides) do
			cmd = cmd .. " " .. util.shell_quote(assign)
		end
	end
	cmd = cmd .. " 2>&1"
	local pipe, err = secenv.io.popen(cmd)
	if not pipe then
		minetest.log("error", "[cpathfind] cannot run build: " .. tostring(err))
		return false
	end
	local out = pipe:read("*a") or ""
	local ok = util.command_ok(pipe:close())
	util.log_output(ok, out)
	return ok
end

local DEFAULT_THREAD_COUNT = 2
local DEFAULT_MAPCACHE_TIMEOUT = 30 * 60
local MIN_MAPCACHE_TIMEOUT = 60

local function worker_thread_count()
	local raw = minetest.settings:get("cpathfind.THREAD_COUNT")
	local n = tonumber(raw)
	if type(n) ~= "number" or n < 1 or n ~= math.floor(n)
			or n == math.huge then
		if raw ~= nil and raw ~= "" then
			minetest.log("warning", "[cpathfind] invalid cpathfind.THREAD_COUNT="
				.. tostring(raw) .. ", using " .. DEFAULT_THREAD_COUNT)
		end
		return DEFAULT_THREAD_COUNT
	end
	return n
end

local function mapcache_timeout()
	local raw = minetest.settings:get("cpathfind.MAPCACHE_TIMEOUT")
	local n = tonumber(raw)
	if type(n) ~= "number" or n ~= math.floor(n)
			or n == math.huge then
		if raw ~= nil and raw ~= "" then
			minetest.log("warning", "[cpathfind] invalid cpathfind.MAPCACHE_TIMEOUT="
				.. tostring(raw) .. ", using " .. DEFAULT_MAPCACHE_TIMEOUT)
		end
		return DEFAULT_MAPCACHE_TIMEOUT
	end
	if n < MIN_MAPCACHE_TIMEOUT then
		if raw ~= nil and raw ~= "" then
			minetest.log("warning", "[cpathfind] cpathfind.MAPCACHE_TIMEOUT="
				.. tostring(raw) .. " is below " .. MIN_MAPCACHE_TIMEOUT
				.. ", using " .. MIN_MAPCACHE_TIMEOUT)
		end
		return MIN_MAPCACHE_TIMEOUT
	end
	return n
end

local function log_output()
	local raw = minetest.settings:get("cpathfind.LOG_OUTPUT")
	if type(raw) ~= "string" then
		return nil
	end
	raw = raw:match("^%s*(.-)%s*$")
	if raw == "" then
		return nil
	end
	return raw
end

function cpathfind.initialize()
	local native = cpathfind.native
	if not native then
		return nil
	end
	local n = worker_thread_count()
	local timeout = mapcache_timeout()
	local log_path = log_output()
	minetest.log("action", "[cpathfind] worker thread count: " .. n)
	minetest.log("action", "[cpathfind] map cache timeout: " .. timeout .. "s")
	if log_path then
		minetest.log("action", "[cpathfind] log output: " .. log_path)
	end
	return native.initialize({
		thread_count = n,
		timeout = timeout,
		cid = cpathfind.build_cid_info(),
		log_output = log_path,
	})
end

function cpathfind.shutdown()
	local native = cpathfind.native
	if not native then
		return nil
	end
	return native.shutdown()
end

function cpathfind.load_native(secenv)
	if not secenv then
		minetest.log("error", "[cpathfind] Failed to load insecure environment," ..
			" please add this mod to the trusted mods list.")
		return
	end
	if not cpathfind.run_build(secenv) then
		minetest.log("error", "[cpathfind] native build failed.")
		return
	end

	local so = minetest.get_worldpath() .. DIR_DELIM .. "bin" .. DIR_DELIM ..
		"cpathfind.so"
	minetest.log("action", "[cpathfind] loading library at " .. so)
	local opener, err = secenv.package.loadlib(so, "luaopen_cpathfind")
	if not opener then
		minetest.log("error", "[cpathfind] loadlib failed: " .. tostring(err))
		return
	end

	local ok, lib = pcall(opener)
	if not ok then
		minetest.log("error", "[cpathfind] luaopen_cpathfind failed: " ..
			tostring(lib))
		return
	end

	cpathfind.native = lib
	minetest.log("action", "[cpathfind] native library loaded.")
end
