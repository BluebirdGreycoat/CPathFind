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

-- If need_blocks is a filled mapblock cuboid, one VoxelManip covers the
-- same tiles as one-per-block ingest (push_blocks already splits 16^3).
-- Sparse lists keep the per-block path so a path job does not emerge the
-- bounding AABB of far-apart misses.
local function cuboid_extent(need_blocks)
	local n = #need_blocks
	if n == 0 then
		return nil
	end
	local minx = need_blocks[1].x
	local miny = need_blocks[1].y
	local minz = need_blocks[1].z
	local maxx, maxy, maxz = minx, miny, minz
	for i = 2, n do
		local bp = need_blocks[i]
		if bp.x < minx then minx = bp.x end
		if bp.y < miny then miny = bp.y end
		if bp.z < minz then minz = bp.z end
		if bp.x > maxx then maxx = bp.x end
		if bp.y > maxy then maxy = bp.y end
		if bp.z > maxz then maxz = bp.z end
	end
	local vol = (maxx - minx + 1) * (maxy - miny + 1) * (maxz - minz + 1)
	if vol ~= n then
		return nil
	end
	return {
		x = minx * 16,
		y = miny * 16,
		z = minz * 16,
	}, {
		x = maxx * 16 + 15,
		y = maxy * 16 + 15,
		z = maxz * 16 + 15,
	}
end

-- TODO: this issues one VoxelManip per result list (or per BlockPos if
-- the list is sparse). It does not skip mapblocks already pushed earlier
-- in the same poll, and it cannot see other jobs' lists. A native
-- uncached-subset helper would skip cache hits without a batch union;
-- merging overlapping cuboids into one VoxelManip still belongs in
-- globalstep_poll, if duplicate ingest is ever a bottleneck.
local function load_need_blocks(need_blocks)
	local minp, maxp = cuboid_extent(need_blocks)
	if minp then
		local vm = minetest.get_voxel_manip()
		vm:read_from_map(minp, maxp)
		cpathfind.push_blocks(vm)
		return
	end
	for _, bp in ipairs(need_blocks) do
		local bminp, bmaxp = block_extent(bp)
		local vm = minetest.get_voxel_manip()
		vm:read_from_map(bminp, bmaxp)
		cpathfind.push_blocks(vm)
	end
end

-- True if this result was a park (need-data or time-slice). All jobs
-- resume through resume_job so find_path and on_*_result share I/O.
-- TODO: each suspended result loads here independently. After a
-- globalstep_poll union load, this should skip load_need_blocks and
-- only resume, if duplicate ingest is ever a bottleneck.
function cpathfind.finish_or_resume(r)
	if not r.suspended then
		return false
	end
	if r.need_blocks and #r.need_blocks > 0 then
		-- This function blocks until C++ has copied everything.
		-- This means resume_job will NOT be called until all the
		-- blocks it requested have been ingested; so the job does not spin.
		load_need_blocks(r.need_blocks)
	end
	local ok, err = cpathfind.resume_job(r.id)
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
