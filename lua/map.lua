-- Client docs: mods/cpathfind/API.md (Map cache).

function cpathfind.push_blocks(vm)
	local native = cpathfind.native
	if not native then
		return nil, "cpathfind: not loaded"
	end
	return native.push_blocks(vm)
end

function cpathfind.evict_blocks()
	local native = cpathfind.native
	if not native then
		return nil, "cpathfind: not loaded"
	end
	return native.evict_blocks()
end

function cpathfind.drop_blocks(positions)
	local native = cpathfind.native
	if not native then
		return nil, "cpathfind: not loaded"
	end
	return native.drop_blocks(positions)
end

-- Engine hashes are mapblock positions. In-flight MapView copies keep
-- the old snapshot; the next job's pull_block misses and parks.
function cpathfind.on_mapblocks_changed(modified_blocks)
	if not cpathfind.native or not modified_blocks then
		return
	end
	local positions = {}
	for hash in pairs(modified_blocks) do
		positions[#positions + 1] = minetest.get_position_from_hash(hash)
	end
	if #positions == 0 then
		return
	end
	cpathfind.drop_blocks(positions)
end

-- Generation token so a later after-chain replaces this instead of stacking.
cpathfind.evict_gen = (cpathfind.evict_gen or 0) + 1
local evict_gen = cpathfind.evict_gen

local function evict_tick()
	if cpathfind.evict_gen ~= evict_gen then
		return
	end
	if cpathfind.native then
		cpathfind.evict_blocks()
	end
	minetest.after(60, evict_tick)
end

minetest.after(60, evict_tick)

-- Must register at load (lua_api.md). Once-flag so this does not stack.
if not cpathfind.mapblocks_changed_hook then
	cpathfind.mapblocks_changed_hook = true
	minetest.register_on_mapblocks_changed(function(modified_blocks)
		cpathfind.on_mapblocks_changed(modified_blocks)
	end)
end
