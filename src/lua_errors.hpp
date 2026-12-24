#pragma once

// Lua error strings. Macros so lua_pushliteral can still take a string
// literal (sizeof), and luaL_error formats stay in one place.

// lua_pushliteral
#define LERR_NOT_INITIALIZED         "cpathfind: not initialized"
#define LERR_FAILED_TO_QUEUE         "cpathfind: failed to queue"
#define LERR_FAILED_TO_RESUME        "cpathfind: failed to resume"
#define LERR_CID_INFO_ALREADY_LOADED "cpathfind: cid info already loaded"

// luaL_error
#define LERR_CID_INFO_MUST_BE_TABLE          "cpathfind: cid info[%d] must be a table"
#define LERR_CID_INFO_NAME_MUST_BE_STRING    "cpathfind: cid info[%d] name must be a string"
#define LERR_CID_INFO_GROUPS_MUST_BE_TABLE   "cpathfind: cid info[%d] groups must be a table"
#define LERR_CID_INFO_COLLISION_MUST_BE_TABLE "cpathfind: cid info[%d] collision must be a table"
#define LERR_CID_INFO_PARAMTYPE2_MUST_BE_STRING "cpathfind: cid info[%d] paramtype2 must be a string"
#define LERR_CID_INFO_UNKNOWN_BOX_TYPE       "cpathfind: cid info[%d] unknown collision type"
#define LERR_CID_INFO_BOX_MUST_BE_TABLE      "cpathfind: cid info[%d] collision box must be a table"
#define LERR_CID_DUPLICATE_NAME              "cpathfind: cid info duplicate name \"%s\""
#define LERR_CID_OUT_OF_RANGE                "cpathfind: cid must be an integer 0..65535"
#define LERR_EXPECTED_VECTOR_FIELD           "cpathfind: expected vector.%s"
#define LERR_EXPECTED_FIELD                  "cpathfind: expected %s"
#define LERR_FIELD_OUT_OF_RANGE              "cpathfind: %s out of range"
#define LERR_WORLDPOS_OUT_OF_RANGE           "cpathfind: WorldPos out of int16 range"
#define LERR_BLOCKPOS_OUT_OF_RANGE           "cpathfind: BlockPos out of int16 range"
#define LERR_EXPECTED_HEURISTIC              "cpathfind: expected heuristic"
#define LERR_UNKNOWN_HEURISTIC               "cpathfind: unknown heuristic"
#define LERR_EXPECTED_STEP_COST              "cpathfind: expected step_cost"
#define LERR_UNKNOWN_STEP_COST               "cpathfind: unknown step_cost"
#define LERR_EXPECTED_HEURISTIC_WEIGHT       "cpathfind: expected heuristic_weight"
#define LERR_HEURISTIC_WEIGHT_OUT_OF_RANGE   "cpathfind: heuristic_weight out of range"
#define LERR_EXPECTED_SIDE_PICK              "cpathfind: expected side_pick"
#define LERR_UNKNOWN_SIDE_PICK               "cpathfind: unknown side_pick"
#define LERR_VMANIP_NOT_ALIGNED              "cpathfind: VoxelManip is not mapblock-aligned"
#define LERR_VMANIP_VM_NULL                  "cpathfind: VoxelManip vm is null"
#define LERR_VMANIP_DATA_NULL                "cpathfind: VoxelManip m_data/m_flags is null"
#define LERR_VMANIP_METHOD_MISSING           "cpathfind: VoxelManip:%s missing"
#define LERR_VMANIP_METHOD_NOT_TABLE         "cpathfind: VoxelManip:%s did not return a table"
#define LERR_VMANIP_LENGTH_MISMATCH          "cpathfind: VoxelManip %s length %u != volume %u"
#define LERR_VMANIP_GET_EMERGED_AREA_MISSING "cpathfind: VoxelManip:get_emerged_area missing"
#define LERR_VMANIP_DELETED                  "cpathfind: VoxelManip has been deleted"
#define LERR_VMANIP_HOST_COPY_MISMATCH       "cpathfind: host m_data copy does not match get_data"
