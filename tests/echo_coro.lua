-- Stackful-coroutine echo PoC. Same park/resume as echo.lua; suspends lives
-- on the C++ coroutine stack.

local chat_msg = cpathfind.test_chat

function cpathfind.post_echo_coro(text, player, on_done, userdata)
	local E = cpathfind.native
	if not E then
		return nil, "cpathfind: not loaded"
	end
	local job_id, err = E.post_echo_coro(text, player)
	cpathfind.record_job_callback(job_id, on_done, userdata)
	return job_id, err
end

function cpathfind.resume_echo_coro(job_id)
	local E = cpathfind.native
	if not E then
		return nil, "cpathfind: not loaded"
	end
	return E.resume_echo_coro(job_id)
end

-- Runs when the job returns. Must resume or finish.
local function callback(r)
	chat_msg(r.player, ("%s (from coro job: %d, suspends: %d)"):format(
		r.text, r.id, r.suspends))
	if r.suspended then
		local ok, resume_err = cpathfind.resume_echo_coro(r.id)
		if not ok then
			error(resume_err or "cpathfind: resume_echo_coro failed")
		end
	end
end

if not cpathfind.echo_coro_test then
	cpathfind.echo_coro_test = true

	minetest.register_chatcommand("cpathfind_coro", {
		params = "<text>",
		description = "Echo a string through the native coroutine worker (PoC).",
		privs = {server = true},
		func = function(name, param)
			param = param:match("^%s*(.-)%s*$") or ""
			if param == "" then
				return false, "Usage: /cpathfind_coro <text>"
			end
			local job_id, err = cpathfind.post_echo_coro(param, name, callback)
			if not job_id then
				return false, err or "cpathfind: worker unavailable."
			end
			return true, ("Test queued: job " .. job_id)
		end,
	})
end
