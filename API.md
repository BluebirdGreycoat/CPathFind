# Public API

Except where noted, all APIs are non-blocking.

- `cpathfind.find_path`: Find a path from start to goal.
- `cpathfind.find_nodes_in_area`: Find matching nodes in an AABB.
- `cpathfind.find_nodes_in_area_under_air`: Same as `find_nodes_in_area`,
  but only nodes with air above them.
- `cpathfind.find_nodes_adjacent`: Same as `find_nodes_in_area`, but only
  nodes next to a named neighbor.
- `cpathfind.find_walkable_surfaces`: Find walkable floors with valid
  body space above them.
- `cpathfind.find_clusters`: Find 6-dir connected clusters of named
  nodes in an AABB.
- `cpathfind.push_blocks`: Copy a VoxelManip's mapblocks into the process
  map cache. This function blocks until the copy is complete.
- `cpathfind.evict_blocks`: Drop map-cache entries unused longer than
  the configured timeout (default 30 minutes).
- `cpathfind.drop_blocks`: Immediately remove listed mapblocks from the
  cache.

# cpathfind.find_path

High-level non-blocking pathfind. Algorithm work runs async inside the library.
The client callback sees a result table (or `nil`) plus stats.

This is not `core.find_path`: it does not block the server thread, and it has no
`"A*_noprefetch"` algorithm.

## Call

```lua
local job_id, err = cpathfind.find_path(args, on_done, userdata)
```

`args` is copied; the caller table is not mutated. Unknown keys on `args` are
ignored.

### Immediate returns

- `job_id` (number): queued. The callback runs later from the poll loop.
- `nil, err` (string):
  - `"cpathfind: not loaded"` — native library missing.
  - `"cpathfind: expected argument table"`
  - `"cpathfind: expected callback"`
  - `"cpathfind: expected centerline"` — `centerline` set and not a boolean.
  - `"cpathfind: unknown algorithm"` — not `"A*"`, `"Dijkstra"`, or `"Bidirectional A*"`.
  - `"cpathfind: failed to queue"` — worker would not accept the job.
  - `"cpathfind: not initialized"` — library closed.

Bad field types/ranges on the options table __raise__ (`luaL_error`) instead of
returning `nil, err`. Do not pass malformed arguments.

There is no cancel API. Dropping the callback is not supported once posted.

### Callback

```lua
function on_done(result, userdata, stats)
```

Called __once__, on the final result only.

- `result`: `nil` if no path, otherwise a table:
  - `path`: 1-based array of `{x, y, z}` node waypoints, __start first, goal last__.
    Integers (engine `v3s16`) unless `centerline` is on and
    `path_xz > 1`, in which case x/z may be `n+0.5`.
  Later keys (edge flags, metadata) land on this table. Empty paths and
  other internal failures all result in the callback receiving `nil`.
- `userdata`: the third argument to `find_path`, or `nil`.
- `stats`: table of running totals for that job (see below). Present on success
  and on `nil` result.

Same `start` and `goal`: `result.path` is a single waypoint.

## Options (`args`)

Required: `start`, `goal`, `algorithm`. Everything else may be omitted (`nil`).

Positions are tables with numeric `x`, `y`, `z` in __int16__ range
(`-32768..32767`). Use integer node coordinates; fractions truncate toward zero.

If `start` or `goal` is not itself a standable/climbable origin but lies
inside the body prism of a nearby one (`path_xz` × `path_height` AABB), it
is replaced by the nearest such origin. The callback `result.path` is still
__start first, goal last__ after that snap.

| Field | Default | Notes |
| --- | --- | --- |
| `start` | required | `{x, y, z}` |
| `goal` | required | `{x, y, z}` |
| `algorithm` | required | `"A*"`, `"Dijkstra"`, or `"Bidirectional A*"` |
| `max_jump` | `1` | integer `0..32` |
| `max_drop` | `1` | integer `0..32` |
| `path_height` | `1` | body cells above the waypoint, integer `1..16` |
| `path_xz` | `1` | footprint width/depth, integer `1..16` |
| `centerline` | `false` | shift finished waypoints to the XZ body center. No-op when `path_xz` is 1 |
| `dangerous_paths` | `false` | allow liquid / hurt as floor or body |
| `diagonal_paths` | `false` | same-Y 8-dir (ground) or 26-dir (flying) |
| `closed_diagonals` | `true` | skip closed-corner squeezes; no-op if `diagonal_paths` is off |
| `closed_verticals` | `true` | skip vertical L-squeezes on jump/drop |
| `enable_climbing` | `false` | ground only: emit `±Y` climb neighbors |
| `jump_climb` | `true` | jump from a climbable non-standable pose |
| `jump_drop` | `true` | drop from a climbable non-standable pose |
| `flying_paths` | `false` | air lattice instead of ground jump/drop/climb |
| `heuristic` | auto | `A*` and `Bidirectional A*`; Dijkstra parses and ignores |
| `step_cost` | `"Fixed"` | `A*`, `Bidirectional A*`, and Dijkstra |
| `heuristic_weight` | `1` | `A*` and `Bidirectional A*`; Dijkstra parses and ignores |
| `side_pick` | `"Cardinality"` | `Bidirectional A*` only; `A*` and Dijkstra parse and ignore |
| `max_expansions` | `50000` | integer `0..2^32-1` |
| `expansions_per_slice` | `4096` | integer `1..2^32-1`; yield the worker after this many closes |
| `search_distance` | `0` | integer `0..65535`; `0` = unlimited |
| `avoid_positions` | none | dense array of `{x, y, z}`; those nodes are do-not-enter |

### Neighborhood

__Ground__ (`flying_paths` false): standable cells (walkable floor under a
`path_height` × `path_xz` body). Same-Y steps are 4-dir, or 8-dir when
`diagonal_paths` is on. Jump/drop are 4-dir cardinal XZ per Y offset in
`[-max_drop, -1] ∪ [1, max_jump]`. Climb is pure `±Y` when `enable_climbing`
is on. Typical walk: stand at a ladder base, then climb.

__Flying__ (`flying_paths` true): exclusive of that ground lattice. 6-dir unit
steps, or 26-dir when `diagonal_paths` is on. Jump/drop/climb offsets are not
mixed in. Destinations use body space only (no floor).

`closed_diagonals` on ground skips a same-Y diagonal whose two adjacent body
columns both fail standable. On flying 26-dir it skips a multi-axis step that
clips the unit box.

Ground hDiag4 and flying 26-dir also require the destination and every
clipped body cell to allow cid `corner_entry` (on for every node except
doors). Cardinal neighbors (card4, air6, jump/drop, climb) do not consult
that flag.

### `step_cost`

- omit / `"Fixed"`: every neighbor costs `1`.
- `"Euclidean"`: 3D length of the `WorldPos` delta (cardinal `1`, face diagonal
  `√2`, a jump like `(1,3,0)` ~`3.16`).
- Unknown names error.

### `heuristic` (`A*` and `Bidirectional A*`)

Valid strings are "Manhattan", "Chebyshev", "Distance".

Omitting this lets the algorithm choose a default. The string `"Default"` is not
accepted. Unknown names raise an error. Inadmissible names for the current
neighborhood settings reverts to auto.

__Fixed auto:__ flying 6-dir Manhattan; flying 26-dir Chebyshev; ground
jump/drop. Flying 26-dir bans Manhattan and Distance. Ground bans Distance;
Manhattan unless 4-dir and `max_jump=max_drop=1`; Chebyshev unless
`max_jump=max_drop=1`.

__Euclidean auto:__ flying 6-dir Manhattan, otherwise Distance. Chebyshev and
Distance always allowed. Manhattan only if 6-connected (flying 4/6-dir, or
ground 4-dir with `max_jump=max_drop=1`).

Dijkstra errors on an unknown `heuristic` string, otherwise ignores the field.

`Bidirectional A*` uses the same resolved heuristic in both directions.
The backward search estimates start→n in G (`heuristic(start, n)`), which
matters for Default ground auto when `max_jump ≠ max_drop`.

### `heuristic_weight` (`A*` and `Bidirectional A*`)

omit / `1`: classic `A*` (`f = g + h`). `>1`: weighted `A*` (`f = g + w*h`); fewer
expansions, not guaranteed shortest. Must be finite and `> 0`. Typical game
weights `1.5`–`3`. Dijkstra ignores this. Weighted `Bidirectional A*` uses the
same inflated f on both sides and does not claim `C*`.

### `side_pick` (`Bidirectional A*`)

Which search to expand next. Each pick still expands that side's min-`f`
node. Omit / `"Cardinality"`: Pohl's smaller OPEN (unexpanded discovered
nodes, not lazy heap size). Ties go forward.

Valid strings are `"Cardinality"`, `"Alternating"`, `"Min-f"`, `"Min-g"`.
The string `"Default"` is not accepted. Unknown names raise an error. `A*` and
Dijkstra error on an unknown `side_pick` string, otherwise ignore the field.

| String | Policy |
| --- | --- |
| `"Cardinality"` | smaller unexpanded frontier (Pohl 1971 BHPA) |
| `"Alternating"` | round-robin; one expansion each side |
| `"Min-f"` | side whose current top `f` is smaller |
| `"Min-g"` | side whose current top `g` is smaller |

`"Min-f"` treats both fringes as one best-first queue and can starve a small
disconnected start while a vast goal plain keeps producing lower `f`.
`"Cardinality"` and `"Alternating"` do not. `"Min-g"` compares the `g` of each
side's current min-`f` node (the heap top), not a second min-`g` heap.

### `max_expansions`

Hard cap on fully resolved closes. Hitting the cap finishes as no path (`nil`
in the callback). Ground searches sit on a 2D sheet so `50000` is usually
plenty; flying 26-dir fills a 3D volume and can burn it on a modest path length.
Raise the cap or use `heuristic_weight > 1` for long flying queries.

### `expansions_per_slice`

Max expansions on one worker slice before the job yields the pool thread.
Defaults to `4096` if not set. Smaller values cause a pathfind job to yield more
frequently during a search (so other jobs can run); larger values finish
a long search faster (if the cache is warm) at the expense of temporarily
hogging a worker thread.

### `search_distance`

Similar to Luanti `searchdistance`: the path must stay inside a cuboid,
AABB(`start`, `goal`) grown by this padding on all six sides. `1` confines
search between start and goal. omit / `0`: no cuboid prune.

Unlike `core.find_path`, this argument is optional.

### `avoid_positions`

omit / `nil` / `{}`: no extra blocked nodes. Otherwise a dense 1-based array of
`{x, y, z}` int16 node coordinates (same as `start` / `goal`). Duplicate
positions are ignored.

Each listed node is __do-not-enter__: not floor, not body, not climb, even when
`dangerous_paths` is on. The path will route around them, or fail if they close
every corridor. Coordinates must be exact. Rasterize entity collision (and any
other positions you want the path to route around) into the list.

Do not put `start` or `goal` in the set: seed then fails and the callback gets
`nil`. When pathing _to_ an entity, omit that entity’s cells or use an adjacent
goal.

## Stats

Third callback argument. Counters are job lifetime totals.

| Field | Meaning |
| --- | --- |
| `open` | discovered nodes not yet expanded (`Bidirectional A*` sums both sides; a join node counts twice) |
| `closed` | same as `expansions` |
| `heap` | lazy open-set size (`Bidirectional A*` sums both heaps) |
| `mapblocks` | blocks in this job's map view |
| `expansions` | fully resolved closes (`Bidirectional A*`: sum of both searches) |
| `parks` | need-data or time-slice yields |
| `need` | mapblocks requested on the last park (`0` on finish) |
| `path_len` | waypoint count (`0` if `result` is `nil`) |
| `ms` | wall time from post to this result, includes server delays |
| `work_ms` | time actually running the algorithm |
| `hits` / `misses` | map-view index found vs missing |
| `cache_hits` / `cache_misses` | pull from the process map cache vs miss |
| `last_hits` | last-block shortcut |

If your API call hits `max_expansions` and returns a nil result, that means you
flooded the zone. It is not the same as failure to read the map.

## Example

```lua
local job_id, err = cpathfind.find_path({
	start = startpos,
	goal = goalpos,
	algorithm = "A*",
	max_jump = 1,
	max_drop = 2,
	path_height = 2,
}, function(result, user, stats)
	if result then
		-- walk result.path[1] .. result.path[#result.path]
	else
		-- no path
	end
end, userdata)
```

# cpathfind.find_nodes_in_area

High-level non-blocking find-nodes-in-area. The scan work runs asynchronously
inside the binary. The client callback sees a result table (or `nil`) plus
stats.

This is not `core.find_nodes_in_area`: it does not block the server thread
for the scan, it always returns positions grouped by nodename (no `grouped`
flag), it includes group totals, and missing mapblocks are loaded through
the map cache instead of treated as `ignore`.

## Call

```lua
local job_id, err = cpathfind.find_nodes_in_area(args, on_done, userdata)
```

`args` is read immediately; the caller table is not mutated. Unknown keys
on `args` are ignored.

### Immediate returns

- `job_id` (number): queued. The callback runs later from the poll loop.
- `nil, err` (string):
  - `"cpathfind: not loaded"` — native library missing.
  - `"cpathfind: expected argument table"`
  - `"cpathfind: expected callback"`
  - `"cpathfind: failed to queue"` — worker would not accept the job.
  - `"cpathfind: not initialized"` — library closed.

Bad `minp` / `maxp` / `all_positions` / `counts_only` types/ranges __raise__
(`luaL_error`) instead of returning `nil, err`. Bad `nodenames` (missing, not
a string, or not a dense string array) and oversize AABB still queue; the
callback receives `nil` with `stats.error`.

There is no cancel API. Dropping the callback is not supported once posted.

### Callback

```lua
function on_done(result, userdata, stats)
```

Called __once__, on the final result only.

- `result`: table, or `nil` on API misuse (bad `nodenames`, oversize AABB)
  - `nodes`: only for names with hits (missing key means 0).
    - Default: `{ ["mod:stone"] = { {x, y, z}, ... }, ... }`. Integers
      (engine `v3s16`). Count of a name is `#result.nodes[name]`. Scan
      order inside each list is mapblock Z, Y, X then local z, y, x
      (x-fastest).
    - `counts_only`: `{ ["mod:stone"] = 12, ... }` (a number, not a
      position list). Count of a name is `result.nodes[name] or 0`.
  - `groups`: `{ ["group:tree"] = 4, ... }` keyed by the query string as
    given. Requested groups appear even at 0.
  - `positions`: present only if `all_positions` is true and
    `counts_only` is not. A 1-based array of every hit in scan order.
    Each `{x, y, z}` is the **same table** as in `result.nodes[name]`,
    not a copy.
- `userdata`: the third argument to `find_nodes_in_area`, or `nil`.
- `stats`: table of running totals for that job (see below). Present on
  success and on `nil` result. `stats.error` is set when `result` is `nil`.

An empty `nodenames` list still yields this table (empty maps), not `nil`.

## Options (`args`)

Required: `minp`, `maxp`, `nodenames`. Everything else may be omitted
(`nil`).

Positions are tables with numeric `x`, `y`, `z` in __int16__ range
(`-32768..32767`). Use integer node coordinates; fractions truncate toward
zero. `minp` and `maxp` may be given in any order; each axis is sorted.

Inclusive AABB volume must be ≤ 150000000 (engine `MAX_WORKING_VOLUME`).
Over that the callback receives `nil` with `stats.error` `"API misuse"`.
A max-size scan can occupy a worker until it finishes: this call does
not time-slice.

`nodenames` is copied as strings and translated to content ids on the
worker thread. Unknown names/groups are skipped. A missing or non-string
`nodenames` value is API misuse (callback `nil`, `stats.error`).

| Field | Default | Notes |
| --- | --- | --- |
| `minp` | required | `{x, y, z}` |
| `maxp` | required | `{x, y, z}` |
| `nodenames` | required | a string, or an array of strings. Mix of `"mod:node"` and `"group:foo"`. Unknown names/groups are skipped. |
| `all_positions` | `false` | if true, `result.positions` is a flat array of every hit. Each entry aliases the table already stored under `result.nodes`. Ignored when `counts_only` is true. |
| `counts_only` | `false` | if true, the callback gets counts only: `result.nodes[name]` is a number, `groups` is unchanged, and no position tables are stored or returned. |

## Stats

Third callback argument. Counters are job lifetime totals.

| Field | Meaning |
| --- | --- |
| `mapblocks` | blocks in this job's map view |
| `parks` | need-data yields (`0` on a warm cache; `1` on a cold cuboid) |
| `need` | mapblocks requested on the last park (`0` on finish) |
| `ms` | wall time from post to this result, includes server delays |
| `work_ms` | time actually running the scan |
| `scanned` | voxels visited |
| `matches` | voxels that matched the CID filter |
| `error` | present on abort (`"API misuse"`); omitted on success |

## Example

```lua
local job_id, err = cpathfind.find_nodes_in_area({
	minp = {x = 0, y = 0, z = 0},
	maxp = {x = 15, y = 15, z = 15},
	nodenames = {"default:stone", "group:tree"},
	all_positions = true,
}, function(result, user, stats)
	if not result then
		-- stats.error
		return
	end
	-- #result.nodes["default:stone"]
	-- result.groups["group:tree"]
	-- result.positions[1] == result.nodes["default:stone"][1]
end, userdata)
```

Operator smoke test (`server` privilege):
`/cpathfind_find_nodes [radius] [nodenames...]`. After C++ changes, fully exit
Luanti so autobuild remaps `cpathfind.so`. Compare a modest AABB with
`core.find_nodes_in_area(..., true)` for the same names: positions per nodename
should match (order may differ). `result.groups["group:tree"]` should equal
the sum of `#result.nodes[name]` over members. A cold cache parks once
(`stats.parks == 1`); a repeat of the same AABB parks 0. With
`all_positions`, `#result.positions` equals `stats.matches`, and those
entries are the same tables as in `result.nodes`. With `counts_only`,
`result.nodes[name]` is a number and `result.positions` is omitted.

# cpathfind.find_nodes_in_area_under_air

Same job as `find_nodes_in_area`, except a wanted node counts only when the
node at `(x, y+1, z)` is air (`CONTENT_AIR`). Result shape, options, parks,
volume cap, and abort-via-callback are unchanged.

This is not `core.find_nodes_in_area_under_air`: it does not block the
server thread, it returns grouped `nodes` / `groups` / optional `positions`
(not a flat position list), it supports `counts_only`, and missing
mapblocks are loaded through the map cache. The engine also skips nodes
that **are** air; this API does not — if `"air"` is in `nodenames`,
stacked air matches.

## Call

```lua
local job_id, err = cpathfind.find_nodes_in_area_under_air(args, on_done, userdata)
```

`args` is the same table as `find_nodes_in_area` (`minp`, `maxp`,
`nodenames`, optional `all_positions` / `counts_only`). Immediate returns
and the callback are the same. `y+1` is read even when it sits above
`maxp`; the volume cap is still the node AABB, not the extra row.

## Example

```lua
local job_id, err = cpathfind.find_nodes_in_area_under_air({
	minp = {x = 0, y = 0, z = 0},
	maxp = {x = 15, y = 15, z = 15},
	nodenames = {"default:dirt", "group:soil"},
	all_positions = true,
}, function(result, user, stats)
	if not result then
		-- stats.error
		return
	end
	-- #result.nodes["default:dirt"]
	-- result.groups["group:soil"]
end, userdata)
```

Operator smoke test (`server` privilege):
`/cpathfind_find_nodes_under_air [radius] [nodenames...]`. After C++ changes,
fully exit Luanti so autobuild remaps `cpathfind.so`. Compare a modest
AABB with `core.find_nodes_in_area_under_air` for a **non-air** name as a
position set (`all_positions`); order may differ. A cold cache parks once
(`stats.parks == 1`); a repeat of the same AABB parks 0 (the extra `y+1`
row may add one mapblock layer). With `counts_only`, `result.nodes[name]`
is a number and `result.positions` is omitted.

# cpathfind.find_nodes_adjacent

Same job as `find_nodes_in_area`, except a wanted node counts only when
**any** of its six cardinal neighbors (`±X`, `±Y`, `±Z`, no diagonals)
matches `nearby`. One matching neighbor is enough; the hit does not need
to touch every named nearby node. Result shape, parks, volume cap, and
abort-via-callback are unchanged.

`result.groups` is keyed from `nodenames` only. Nearby `group:` queries
are a predicate, not counted groups.

## Call

```lua
local job_id, err = cpathfind.find_nodes_adjacent(args, on_done, userdata)
```

`args` is the same table as `find_nodes_in_area` (`minp`, `maxp`,
`nodenames`, optional `all_positions` / `counts_only`) plus required
`nearby` (same type as `nodenames`: a string or dense string array,
including `group:`). Immediate returns and the callback are the same.
Neighbors are read even when they sit outside `minp`/`maxp`; the volume
cap is still the node AABB, not the one-node shell.

Missing or bad-type `nearby` is API misuse (callback `nil`,
`stats.error`). An empty `nearby` list (or all unknown names) still
yields the result table with no hits, not `nil`.

## Example

```lua
local job_id, err = cpathfind.find_nodes_adjacent({
	minp = {x = 0, y = 0, z = 0},
	maxp = {x = 15, y = 15, z = 15},
	nodenames = {"default:dirt", "group:soil"},
	nearby = {"air", "group:water"},
	all_positions = true,
}, function(result, user, stats)
	if not result then
		-- stats.error
		return
	end
	-- #result.nodes["default:dirt"]
	-- result.groups["group:soil"]
end, userdata)
```

Operator smoke test (`server` privilege):
`/cpathfind_find_nodes_adjacent [radius] [nodenames...]` (`nearby` is
hardcoded to `"air"`). After C++ changes, fully exit Luanti so autobuild
remaps `cpathfind.so`. For a solid `nodenames` and `nearby = "air"`, hits
are a superset of `find_nodes_in_area_under_air` on the same AABB
(under-air is +Y only). A cold cache parks once (`stats.parks == 1`); a
repeat of the same AABB parks 0 (the grown cuboid may add a one-block
shell). With `counts_only`, `result.nodes[name]` is a number and
`result.positions` is omitted.

# cpathfind.find_walkable_surfaces

High-level non-blocking search for walkable floors that have valid body
space above them. The scan runs asynchronously inside the binary. The
client callback sees a result envelope (or `nil`) plus stats.

This is not a find-nodes job: there is no `nodenames` filter and the
callback is not `nodes` / `groups`. A hit is a walkable node **P** in
the AABB whose standing origin `(P.x, P.y+1, P.z)` passes the
pathfinder's `valid_bodyspace` for the given body size. The returned
positions are the floors, not the standing origins.

## Call

```lua
local job_id, err = cpathfind.find_walkable_surfaces(args, on_done, userdata)
```

`args` is read immediately; the caller table is not mutated. Unknown keys
on `args` are ignored.

### Immediate returns

- `job_id` (number): queued. The callback runs later from the poll loop.
- `nil, err` (string):
  - `"cpathfind: not loaded"` — native library missing.
  - `"cpathfind: expected argument table"`
  - `"cpathfind: expected callback"`
  - `"cpathfind: failed to queue"` — worker would not accept the job.
  - `"cpathfind: not initialized"` — library closed.

Bad `minp` / `maxp` / `path_height` / `path_xz` / `dangerous_paths`
types/ranges __raise__ (`luaL_error`) instead of returning `nil, err`.
Oversize AABB still queues; the callback receives `nil` with
`stats.error`.

There is no cancel API. Dropping the callback is not supported once posted.

### Callback

```lua
function on_done(result, userdata, stats)
```

Called __once__, on the final result only.

- `result`: table, or `nil` on API misuse (oversize AABB)
  - `positions`: 1-based array of `{x, y, z}` floor nodes in scan order
    (mapblock Z, Y, X then local z, y, x, x-fastest). Integers (engine
    `v3s16`). Empty if nothing matched. Later keys land on this table.
- `userdata`: the third argument to `find_walkable_surfaces`, or `nil`.
- `stats`: table of running totals for that job (see below). Present on
  success and on `nil` result. `stats.error` is set when `result` is `nil`.

## Options (`args`)

Required: `minp`, `maxp`. Everything else may be omitted (`nil`).

Positions are tables with numeric `x`, `y`, `z` in __int16__ range
(`-32768..32767`). Use integer node coordinates; fractions truncate toward
zero. `minp` and `maxp` may be given in any order; each axis is sorted.

Inclusive AABB volume must be ≤ 150000000 (engine `MAX_WORKING_VOLUME`).
Over that the callback receives `nil` with `stats.error` `"API misuse"`.
A max-size scan can occupy a worker until it finishes: this call does
not time-slice.

Body size may extend the mapblocks loaded outside the AABB (`+X`/`+Z` by
`path_xz - 1`, `+Y` by `path_height`) so the bodyspace check never misses
a required block. The volume cap is still the node AABB.

| Field | Default | Notes |
| --- | --- | --- |
| `minp` | required | `{x, y, z}` |
| `maxp` | required | `{x, y, z}` |
| `path_height` | `1` | body cells above the floor, integer `1..16` |
| `path_xz` | `1` | footprint width/depth, integer `1..16` |
| `dangerous_paths` | `false` | allow liquid / hurt as floor or body |

Jump, drop, climb, flying, diagonals, `avoid_positions`, and `pass_doors`
are ignored.

## Stats

Third callback argument. Counters are job lifetime totals.

| Field | Meaning |
| --- | --- |
| `mapblocks` | blocks in this job's map view |
| `parks` | need-data yields (`0` on a warm cache; `1` on a cold cuboid) |
| `need` | mapblocks requested on the last park (`0` on finish) |
| `ms` | wall time from post to this result, includes server delays |
| `work_ms` | time actually running the scan |
| `scanned` | voxels visited |
| `matches` | floors that passed walkable + bodyspace |
| `error` | present on abort (`"API misuse"`); omitted on success |

## Example

```lua
local job_id, err = cpathfind.find_walkable_surfaces({
	minp = {x = 0, y = 0, z = 0},
	maxp = {x = 15, y = 15, z = 15},
	path_height = 2,
	path_xz = 1,
}, function(result, user, stats)
	if not result then
		-- stats.error
		return
	end
	-- result.positions[1] .. result.positions[#result.positions]
end, userdata)
```

Operator smoke test (`server` privilege):
`/cpathfind_find_walkable_surfaces [radius] [path_height] [path_xz]`.
After C++ changes, fully exit Luanti so autobuild remaps `cpathfind.so`.
A cold cache parks once (`stats.parks == 1`); a repeat of the same AABB
parks 0 (body size may add mapblock layers past `maxp`).

# cpathfind.find_clusters

High-level non-blocking cluster search. Named nodes in an AABB are
grouped into 6-dir (face-adjacent) connected components, then filtered
(for example by minimum size). The work runs asynchronously inside the
binary. The client callback sees a result envelope (or `nil`) plus stats.

This is not `cluster_find.nearby`: that helper returns one nest cell.
This job returns every match and every surviving cluster. Mixed
nodenames in one query are one membership set: stone next to dirt is
one cluster.

## Call

```lua
local job_id, err = cpathfind.find_clusters(args, on_done, userdata)
```

`args` is read immediately; the caller table is not mutated. Unknown keys
on `args` are ignored.

### Immediate returns

- `job_id` (number): queued. The callback runs later from the poll loop.
- `nil, err` (string):
  - `"cpathfind: not loaded"` — native library missing.
  - `"cpathfind: expected argument table"`
  - `"cpathfind: expected callback"`
  - `"cpathfind: failed to queue"` — worker would not accept the job.
  - `"cpathfind: not initialized"` — library closed.

Bad `minp` / `maxp` / `counts_only` / `min_size` types/ranges __raise__
(`luaL_error`) instead of returning `nil, err`. Bad `nodenames` (missing,
not a string, or not a dense string array) and oversize AABB still
queue; the callback receives `nil` with `stats.error`.

There is no cancel API. Dropping the callback is not supported once posted.

### Callback

```lua
function on_done(result, userdata, stats)
```

Called __once__, on the final result only.

- `result`: table, or `nil` on API misuse (bad `nodenames`, oversize AABB)
  - `positions`: 1-based array of every matching node in scan order,
    including members of clusters dropped by `min_size`. Integers
    (engine `v3s16`). Omitted when `counts_only` is true.
  - `clusters`: dense 1-based array. IDs are 1..N in seed (scan) order
    after filtering. `#result.clusters` is the surviving count. Each
    entry is a table:
    - `count`: member count
    - `centroid`: `{x, y, z}` integer cell nearest the cluster mean
      (always a member)
    - Default: array part is the member `{x, y, z}` tables, the same
      objects as in `result.positions`. `#result.clusters[id]` equals
      `result.clusters[id].count`. `centroid` aliases that member.
    - `counts_only`: no array part and no `result.positions`. Only
      `count` and `centroid`.
- `userdata`: the third argument to `find_clusters`, or `nil`.
- `stats`: table of running totals for that job (see below). Present on
  success and on `nil` result. `stats.error` is set when `result` is `nil`.

An empty `nodenames` list still yields this table (empty `positions` /
`clusters`), not `nil`.

## Options (`args`)

Required: `minp`, `maxp`, `nodenames`. Everything else may be omitted
(`nil`).

Positions are tables with numeric `x`, `y`, `z` in __int16__ range
(`-32768..32767`). Use integer node coordinates; fractions truncate toward
zero. `minp` and `maxp` may be given in any order; each axis is sorted.

Inclusive AABB volume must be ≤ 150000000 (engine `MAX_WORKING_VOLUME`).
Over that the callback receives `nil` with `stats.error` `"API misuse"`.
A max-size scan can occupy a worker until it finishes: this call does
not time-slice.

`nodenames` is copied as strings and translated to content ids on the
worker thread. Unknown names/groups are skipped. A missing or non-string
`nodenames` value is API misuse (callback `nil`, `stats.error`).

| Field | Default | Notes |
| --- | --- | --- |
| `minp` | required | `{x, y, z}` |
| `maxp` | required | `{x, y, z}` |
| `nodenames` | required | a string, or an array of strings. Mix of `"mod:node"` and `"group:foo"`. Unknown names/groups are skipped. |
| `counts_only` | `false` | if true, omit `result.positions` and cluster member arrays; each cluster still has `count` and `centroid`. |
| `min_size` | `1` | drop clusters with fewer members than this. Integer `1..2^32-1`. |

## Stats

Third callback argument. Counters are job lifetime totals.

| Field | Meaning |
| --- | --- |
| `mapblocks` | blocks in this job's map view |
| `parks` | need-data yields (`0` on a warm cache; `1` on a cold cuboid) |
| `need` | mapblocks requested on the last park (`0` on finish) |
| `ms` | wall time from post to this result, includes server delays |
| `work_ms` | time actually running the scan |
| `scanned` | voxels visited |
| `matches` | voxels that matched the CID filter (unfiltered hit count) |
| `clusters` | surviving clusters after `min_size` |
| `error` | present on abort (`"API misuse"`); omitted on success |

## Example

```lua
local job_id, err = cpathfind.find_clusters({
	minp = {x = 0, y = 0, z = 0},
	maxp = {x = 15, y = 15, z = 15},
	nodenames = {"default:stone", "group:tree"},
	min_size = 2,
}, function(result, user, stats)
	if not result then
		-- stats.error
		return
	end
	-- #result.positions
	-- result.clusters[1].count
	-- result.clusters[1].centroid
	-- result.clusters[1][1] == a table in result.positions
end, userdata)
```

Operator smoke test (`server` privilege):
`/cpathfind_find_clusters [radius] [min_size] [nodenames...]`.
After C++ changes, fully exit Luanti so autobuild remaps `cpathfind.so`.
A cold cache parks once (`stats.parks == 1`); a repeat of the same AABB
parks 0.

# Map cache

Process-lifetime 16³ MapBlock snapshots. Jobs read this cache and yield
whenever a block they need is missing. (The cache and supporting Lua-side
mod code is responsible for fetching blocks from the server.) These APIs
pre-warm or invalidate the cache.

If the map cache is modified while a job holds a snapshot of its blocks,
that job continues to use its existing snapshot until completion.

## `cpathfind.push_blocks`

```lua
-- Requires vm:read_from_map() first!
local ok, err = cpathfind.push_blocks(vm)
```

Copies __every__ aligned 16³ tile in `vm` into the cache. There is no
BlockPos argument; extra VoxelManip coverage is ingested, not ignored. A
same BlockPos replaces the previous snapshot.

`vm` is engine `VoxelManip` userdata. `VoxelManip:read_from_map` always
covers complete mapblocks (one node still yields volume 4096). Unaligned
extents __raise__. An empty vm is a no-op.

### Returns

- `true`: inserted (or nothing to insert).
- `nil, "cpathfind: not loaded"` — native library missing.

A malformed `vm` __raises__ a Lua error.

## `cpathfind.evict_blocks`

```lua
local ok, err = cpathfind.evict_blocks()
```

Drops cache entries whose last access time is older than
`cpathfind.MAPCACHE_TIMEOUT` seconds (default **1800**, 30 minutes;
minimum 60). In-flight pathfind jobs keep their block snapshots until
they're done with them.

The mod already runs this every 60s (via `minetest.after`). Changing
the timeout requires a restart.

### Returns

- `true`
- `nil, "cpathfind: not loaded"` — native library missing.

## `cpathfind.drop_blocks`

```lua
local ok, err = cpathfind.drop_blocks(positions)
```

Erases the listed keys immediately. `positions` is a dense 1-based array of
`{x, y, z}` __mapblock__ coordinates (floor-div by 16; node `-1` is block
`-1`), int16 range (`-32768..32767`). Fractions truncate toward zero. These
are not node coordinates; `core.get_position_from_hash` on
`register_on_mapblocks_changed` hashes is already BlockPos.

Empty array is a no-op. Sparse tables truncate at the first hole.

The mod already drops dirty blocks from the engine's
`register_on_mapblocks_changed`. It is unlikely you will ever need to use this.

### Returns

- `true`
- `nil, "cpathfind: not loaded"` — native library missing.

Bad types/ranges __raise__ a Lua error.

## Example

```lua
local vm = minetest.get_voxel_manip()
vm:read_from_map(minp, maxp)
cpathfind.push_blocks(vm)

cpathfind.drop_blocks({
	{x = 0, y = 0, z = 0},
})
```

