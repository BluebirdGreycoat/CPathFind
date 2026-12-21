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

local function block_extent(bp)
	local minp = {
		x = bp.x * 16,
		y = bp.y * 16,
		z = bp.z * 16,
	}
	local maxp = {
		x = minp.x + 15,
		y = minp.y + 15,
		z = minp.z + 15,
	}
	return minp, maxp
end

local function load_need_blocks(need_blocks)
	for _, bp in ipairs(need_blocks) do
		local minp, maxp = block_extent(bp)
		local vm = minetest.get_voxel_manip()
		vm:read_from_map(minp, maxp)
		cpathfind.push_blocks(vm)
	end
end

-- True if this result was a park (need-data or time-slice). Resume is
-- the job package's resume_* so find_path and on_*_result share I/O.
function cpathfind.finish_or_resume(r, resume_fn)
	if not r.suspended then
		return false
	end
	if r.need_blocks and #r.need_blocks > 0 then
		-- This function blocks until C++ has copied everything.
		-- This means a job's resume function will NOT be called until all the
		-- blocks it requested have been ingested; so the job does not spin.
		load_need_blocks(r.need_blocks)
	end
	local ok, err = resume_fn(r.id)
	if not ok then
		error(err or "cpathfind: resume failed")
	end
	return true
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
