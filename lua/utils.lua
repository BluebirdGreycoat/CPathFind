-- Shell and log helpers for the native build/load path.

cpathfind.util = cpathfind.util or {}
local util = cpathfind.util

function util.shell_quote(path)
	return "'" .. path:gsub("'", "'\\''") .. "'"
end

function util.command_ok(rc)
	return rc == true or rc == 0
end

function util.log_output(ok, out)
	out = (out or ""):gsub("[\r\n]+$", "")
	if out == "" then
		return
	end
	local level = ok and "action" or "error"
	for line in (out .. "\n"):gmatch("([^\n]*)\n") do
		if line ~= "" then
			minetest.log(level, "[cpathfind] " .. line)
		end
	end
end
