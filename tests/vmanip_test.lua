
function cpathfind.read_voxelmanip(vm)
	local native = cpathfind.native
	if not native then
		return nil, "cpathfind: not loaded"
	end
	return native.read_voxelmanip(vm)
end

-- Packed cids are native-endian uint16. This host is little-endian.
local function cid_at(blob, i)
	local off = (i - 1) * 2 + 1
	local lo, hi = blob:byte(off, off + 1)
	if not lo or not hi then
		return nil
	end
	return lo + hi * 256
end

local function aligned16(minv, maxv)
	return minv % 16 == 0 and (maxv + 1) % 16 == 0
end

function cpathfind.test_voxelmanip(player_name)
	if not cpathfind.native then
		return false, "cpathfind: not loaded"
	end
	local player = minetest.get_player_by_name(player_name)
	if not player then
		return false, "player is not connected"
	end

	local p = vector.round(player:get_pos())
	local vm = minetest.get_voxel_manip()
	vm:read_from_map(p, p)

	local snap, err = cpathfind.read_voxelmanip(vm)
	if not snap then
		return false, err or "cpathfind.read_voxelmanip failed"
	end

	local emin, emax = vm:get_emerged_area()
	local data = vm:get_data()
	local volume = snap.volume
	if volume ~= #data then
		return false, ("volume %s != #get_data %d"):format(tostring(volume), #data)
	end
	if volume ~= 4096 then
		return false, ("expected one-block volume 4096, got %s"):format(tostring(volume))
	end
	if type(snap.cids) ~= "string" or #snap.cids ~= volume * 2 then
		return false, ("cids length %d != volume*2 %d"):format(
			type(snap.cids) == "string" and #snap.cids or -1, volume * 2)
	end
	if not snap.min or not snap.max
			or snap.min.x ~= emin.x or snap.min.y ~= emin.y or snap.min.z ~= emin.z
			or snap.max.x ~= emax.x or snap.max.y ~= emax.y or snap.max.z ~= emax.z then
		return false, "min/max does not match get_emerged_area"
	end
	if not aligned16(snap.min.x, snap.max.x)
			or not aligned16(snap.min.y, snap.max.y)
			or not aligned16(snap.min.z, snap.max.z) then
		return false, "emerged area is not mapblock-aligned"
	end
	if (not snap.host_layout) ~= (not cpathfind.native.host_layout) then
		return false, ("snap.host_layout %s != native.host_layout %s"):format(
			tostring(snap.host_layout), tostring(cpathfind.native.host_layout))
	end

	for i = 1, volume do
		local cid = cid_at(snap.cids, i)
		if cid ~= data[i] then
			return false, ("get_data mismatch at %d: native %s vs get_data %s"):format(
				i, tostring(cid), tostring(data[i]))
		end
	end

	local host = snap.host_layout and "true" or "false"
	return true, ("OK host_layout=%s volume=%d min=(%d,%d,%d) max=(%d,%d,%d) get_data match"):format(
		host, volume,
		snap.min.x, snap.min.y, snap.min.z,
		snap.max.x, snap.max.y, snap.max.z)
end

if not cpathfind.vmanip_test then
	cpathfind.vmanip_test = true

	minetest.register_chatcommand("cpathfind_vmanip", {
		params = "",
		description = "Copy one mapblock through cpathfind and compare with VoxelManip:get_data.",
		privs = {server = true},
		func = function(name)
			return cpathfind.test_voxelmanip(name)
		end,
	})
end
