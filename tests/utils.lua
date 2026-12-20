-- Test chat helper. The "# Server: " prefix lives here so other test
-- leaves do not repeat it. Each test module localizes cpathfind.test_chat
-- before use.

function cpathfind.test_chat(pname, msg)
	minetest.chat_send_player(pname, ("# Server: %s"):format(msg))
end
