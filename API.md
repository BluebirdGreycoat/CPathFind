# Public API

Except where noted, all APIs are non-blocking.

- `cpathfind.find_path`: Find a path from start to goal.
- `cpathfind.find_nodes_in_area`: Find matching nodes in an area.
- `cpathfind.find_nodes_in_area_under_air`: Same as `find_nodes_in_area`,
  but only nodes with air above them.
- `cpathfind.find_nodes_adjacent`: Same as `find_nodes_in_area`, but only
  nodes next to a named neighbor.
- `cpathfind.find_walkable_surfaces`: Find walkable floors with valid
  body space above them.
- `cpathfind.find_clusters`: Find face-adjacent clusters of named nodes
  in an area.
- `cpathfind.find_visible_from`: Find named nodes in an area that have a
  clear line of sight to a target.
- `cpathfind.bulk_raycast`: Trace many rays and return hit distances.
- `cpathfind.push_blocks`: Copy a VoxelManip's mapblocks into the process
  map cache. This function blocks until the copy is complete.
- `cpathfind.evict_blocks`: Drop map-cache entries unused longer than
  the configured timeout (default 30 minutes).
- `cpathfind.drop_blocks`: Immediately remove listed mapblocks from the
  cache.

# Jobs

The eight jobs (`find_path`, the six `find_*` scans, and `bulk_raycast`)
return immediately and call you back later. Map-cache helpers are not
jobs (see Map cache).

All jobs generally look like this:

```lua
local job_id, err = cpathfind.find_path(args, on_done, userdata)
```

Every job takes the same three arguments: `args` (table), `on_done`
(function), and optional `userdata`. `args` is read immediately and not
mutated. Unknown fields are ignored. Omit anything you do not need.

## Immediate returns

- `job_id` (number): accepted. The callback runs later.
- `nil, err` (string):
  - `"cpathfind: not loaded"` — compiled library missing.
  - `"cpathfind: expected argument table"`
  - `"cpathfind: expected callback"`
  - `"cpathfind: failed to queue"` — the worker would not accept the job.
  - `"cpathfind: not initialized"` — library closed.

A job may list extra immediate errors.

Bad field types or out-of-range values on `args` __throw a Lua error__
instead of returning `nil, err`. Do not pass malformed arguments.

Some mistakes still get accepted. The callback then gets `result = nil`
and `stats.error` `"API misuse"` (bad `nodenames`, area too large, too
many `bulk_raycast` ray-steps).

There is no way to cancel a job. Dropping the callback is not supported
once the job is posted.

## Callback

```lua
function on_done(result, userdata, stats)
```

Called __once__, when the job is finished.

- `result`: a table, or `nil` (no path, or API misuse). Shape is per job.
- `userdata`: the third argument, or `nil`.
- `stats`: always present, on success and on `nil` result. See Stats.

## Scan jobs

`find_nodes_in_area`, `find_nodes_in_area_under_air`,
`find_nodes_adjacent`, `find_walkable_surfaces`, `find_clusters`, and
`find_visible_from`
share a box (`minp`, `maxp`, either corner first). Both corners are
included. The box may contain at most 150000000 nodes (the engine
working-volume limit). Over that, the callback gets `nil` with
`stats.error` `"API misuse"`. These scans do not pause to share the
worker with other jobs; a maximum-size scan keeps a worker until it
finishes (they still pause if mapblocks are missing).

When the job takes `nodenames`, it is a node/group name, or a list of such
(`"mod:node"` or `"group:foo"`). Unknown names and groups
are skipped. A missing or non-string value is API misuse. An empty list
still calls back with an empty result table, not `nil`.

# Stats

Every job callback receives a `stats` table of totals for that job. It is
present on success and on `nil` result.

| Field | Meaning |
| --- | --- |
| `mapblocks` | mapblocks this job has loaded |
| `parks` | times the job paused for missing map data or to share the worker (`0` if the cache already had the blocks) |
| `need` | mapblocks requested on the last pause (`0` when finished) |
| `ms` | wall-clock milliseconds from queue to this result, including server delays |
| `work_ms` | milliseconds actually running the job |
| `hits` / `misses` | lookups that found vs did not find a block among those this job has loaded |
| `cache_hits` / `cache_misses` | found in the process map cache vs not |
| `last_hits` | lookups that reused the last mapblock |

Jobs add extra fields, listed in each function.

__Path Jobs__:

| Field | Meaning |
| --- | --- |
| `open` | nodes found but not yet expanded (`Bidirectional A*` adds both searches; a meeting point counts twice) |
| `closed` | same as `expansions` |
| `heap` | pending-queue size (`Bidirectional A*` adds both queues) |
| `expansions` | nodes the search has finished (`Bidirectional A*`: both searches added together) |
| `path_len` | waypoint count (`0` if `result` is `nil`) |

__Scan Jobs__:

| Field | Meaning |
| --- | --- |
| `scanned` | nodes visited |
| `matches` | nodes that matched (`find_walkable_surfaces`: floors that passed walkable plus body space; `find_clusters`: matches before the size filter; `find_visible_from`: nodes that passed the raycast) |
| `skipped` | covering mapblocks the CID shortlist ruled out |
| `clusters` | `find_clusters` only: clusters left after `min_size` / `max_size` |
| `candidates` | `find_visible_from` only: named nodes before the raycast |
| `error` | set when the job failed (`"API misuse"`); omitted on success |

`bulk_raycast` uses `scanned` (occupancy tests), `matches` (rays with
distance `>= 0`), and `error`.

# cpathfind.find_path

Signature: `job_id, err = cpathfind.find_path(args, on_done, userdata)`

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

Find a path from start to goal. This is not `core.find_path`: it does
not block the server, and it has no `"A*_noprefetch"` algorithm.

Can also fail immediately with `"cpathfind: unknown algorithm"` or
`"cpathfind: expected centerline"`.

`result` is `nil` if no path, otherwise a table:

- `path`: a list of `{x, y, z}` waypoints, __start first, goal last__.
  Whole numbers unless `centerline` is on and `path_xz > 1`, in which
  case x/z may be `n+0.5`. Empty paths and other internal failures all result in
  the callback receiving `nil`.

Same `start` and `goal`: `result.path` is a single waypoint.

If `start` or `goal` is not itself a node you can stand or climb at, but
sits inside the body of a nearby one (`path_xz` × `path_height` box), it
is moved to the nearest such node. The callback `result.path` is still
__start first, goal last__ after that move.

Extra `stats` fields: `open`, `closed`, `heap`, `expansions`, `path_len`.

## Options (`args`)

| Field | Default | Notes |
| --- | --- | --- |
| `start` | required | `{x, y, z}` |
| `goal` | required | `{x, y, z}` |
| `algorithm` | required | `"A*"`, `"Dijkstra"`, or `"Bidirectional A*"` |
| `max_jump` | `1` | integer `0..32` |
| `max_drop` | `1` | integer `0..32` |
| `path_height` | `1` | body cells above the waypoint, integer `1..16` |
| `path_xz` | `1` | footprint width/depth, integer `1..16` |
| `centerline` | `false` | shift finished waypoints to the XZ body center. Does nothing when `path_xz` is 1 |
| `dangerous_paths` | `false` | allow liquid / hurt as floor or body |
| `diagonal_paths` | `false` | same-height diagonals on ground, or 26-direction steps when flying |
| `closed_diagonals` | `true` | skip blocked-corner squeezes; does nothing if `diagonal_paths` is off |
| `closed_verticals` | `true` | skip L-shaped vertical squeezes on jump/drop |
| `enable_climbing` | `false` | ground only: also consider straight up/down climb steps |
| `jump_climb` | `true` | jump from a climbable node you cannot stand on |
| `jump_drop` | `true` | drop from a climbable node you cannot stand on |
| `flying_paths` | `false` | fly through air instead of walking on floors (no jump/drop/climb) |
| `heuristic` | auto | `A*` and `Bidirectional A*`; Dijkstra reads this and ignores it |
| `step_cost` | `"Fixed"` | `A*`, `Bidirectional A*`, and Dijkstra |
| `heuristic_weight` | `1` | `A*` and `Bidirectional A*`; Dijkstra reads this and ignores it |
| `side_pick` | `"Cardinality"` | `Bidirectional A*` only; `A*` and Dijkstra read this and ignore it |
| `max_expansions` | `50000` | integer `0..2^32-1` |
| `expansions_per_slice` | `4096` | integer `1..2^32-1`; pause after this many finished nodes so other jobs can run |
| `search_distance` | `0` | integer `0..65535`; `0` = unlimited |
| `avoid_positions` | none | list of `{x, y, z}`; those nodes are blocked |

### Neighborhood

__Ground__ (`flying_paths` false): nodes you can stand on (walkable floor
under a `path_height` × `path_xz` body). Same-height steps are the four
cardinals, or eight directions when `diagonal_paths` is on. Jump and drop
are the four cardinals for each height offset in
`[-max_drop, -1] ∪ [1, max_jump]`. Climb is straight up/down when
`enable_climbing` is on. Typical walk: stand at a ladder base, then climb.

__Flying__ (`flying_paths` true): instead of that ground movement. Six
directions (the four cardinals plus up/down), or 26 directions when
`diagonal_paths` is on. Jump, drop, and climb are not mixed in.
Destinations need body space only (no floor).

`closed_diagonals` on ground skips a same-height diagonal whose two
adjacent body columns both fail as standing spots. On flying 26-direction
movement it skips a multi-axis step that clips the one-node box.

Ground diagonals and flying 26-direction steps also require that the
destination and every body cell the step clips through allow corner
entry (on for every node except doors). Straight steps (cardinals, flying
up/down, jump/drop, climb) do not check that.

### `step_cost`

- omit / `"Fixed"`: every neighbor costs `1`.
- `"Euclidean"`: 3D length of the step (cardinal `1`, face diagonal
  `√2`, a jump like `(1,3,0)` ~`3.16`).
- Unknown names error.

### `heuristic` (`A*` and `Bidirectional A*`)

Valid strings are "Manhattan", "Chebyshev", "Distance".

Omitting this lets the algorithm choose a default. The string `"Default"`
is not accepted. Unknown names throw an error. Names that can overestimate
for the current movement settings fall back to auto.

__Fixed auto:__ flying 6-direction Manhattan; flying 26-direction
Chebyshev; ground jump/drop. Flying 26-direction bans Manhattan and
Distance. Ground bans Distance; Manhattan unless cardinal-only and
`max_jump=max_drop=1`; Chebyshev unless `max_jump=max_drop=1`.

__Euclidean auto:__ flying 6-direction Manhattan, otherwise Distance.
Chebyshev and Distance always allowed. Manhattan only if every step is
along a single axis (flying without diagonals, or ground cardinal-only
with `max_jump=max_drop=1`).

Dijkstra errors on an unknown `heuristic` string, otherwise ignores the
field.

`Bidirectional A*` uses the same resolved heuristic in both directions.
The backward search estimates start→n as `heuristic(start, n)`, which
matters when the heuristic is chosen automatically on the ground and
`max_jump ≠ max_drop`.

### `heuristic_weight` (`A*` and `Bidirectional A*`)

omit / `1`: classic `A*` (`f = g + h`). `>1`: weighted `A*`
(`f = g + w*h`); fewer expansions, not guaranteed shortest. Must be
finite and `> 0`. Typical game weights `1.5`–`3`. Dijkstra ignores this.
Weighted `Bidirectional A*` uses the same inflated estimate on both
sides and is not guaranteed to find a shortest path.

### `side_pick` (`Bidirectional A*`)

Which search to expand next. Each pick still expands that side's lowest
estimated-cost node. Omit / `"Cardinality"`: the side with fewer nodes
still waiting to be expanded (not the raw queue length). Ties go
forward.

Valid strings are `"Cardinality"`, `"Alternating"`, `"Min-f"`, `"Min-g"`.
The string `"Default"` is not accepted. Unknown names throw an error.
`A*` and Dijkstra error on an unknown `side_pick` string, otherwise
ignore the field.

| String | Policy |
| --- | --- |
| `"Cardinality"` | smaller number of waiting nodes |
| `"Alternating"` | round-robin; one expansion each side |
| `"Min-f"` | side whose current best estimated cost is smaller |
| `"Min-g"` | side whose current best distance-so-far is smaller |

`"Min-f"` treats both sides as one best-first queue and can starve a
small disconnected start while a vast goal plain keeps producing lower
estimates. `"Cardinality"` and `"Alternating"` do not. `"Min-g"` compares
the distance-so-far of each side's current best estimated-cost node (the
front of that queue), not a second queue ordered by distance-so-far.

### `max_expansions`

Hard cap on nodes the search is allowed to scan. Hitting the cap
finishes as no path (`nil` in the callback): that means you flooded the zone,
not that the map failed to load. Ground searches stay on
floors so `50000` is usually plenty; flying 26-direction fills volume and
can burn it on a modest path length. Raise the cap or use
`heuristic_weight > 1` for long flying queries.

### `expansions_per_slice`

Max nodes finished on one worker turn before the job pauses so other
jobs can run. Defaults to `4096` if not set. Smaller values pause more
often; larger values finish a long search faster (if the cache already
has the blocks) at the expense of keeping a worker busy.

### `search_distance`

Similar to Luanti `searchdistance`: the path must stay inside a box
around `start` and `goal`, grown by this padding on all six sides. `1`
confines search between start and goal. omit / `0`: no box limit.

Unlike `core.find_path`, this argument is optional.

### `avoid_positions`

omit / `nil` / `{}`: no extra blocked nodes. Otherwise a list of
`{x, y, z}` node coordinates (same as `start` / `goal`) with no gaps.
Duplicate positions are ignored.

Each listed node is blocked: not floor, not body, not climb, even when
`dangerous_paths` is on. The path will route around them, or fail if they
close every corridor. Coordinates must be exact. Turn entity collision
(and any other positions you want the path to avoid) into this list of
nodes.

Do not put `start` or `goal` in the set: the search then fails and the
callback gets `nil`. When pathing _to_ an entity, omit that entity's
cells or use an adjacent goal.

# cpathfind.find_nodes_in_area

Signature: `job_id, err = cpathfind.find_nodes_in_area(args, on_done, userdata)`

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

Find matching nodes in an area. This is not `core.find_nodes_in_area`:
it always returns positions grouped by nodename (no `grouped` flag), it
includes group totals, and missing mapblocks are loaded through the map
cache instead of treated as `ignore`.

`result` is `nil` on API misuse (bad `nodenames`, area too large),
otherwise:

- `nodes`: only for names with hits (missing field means 0).
  - Default: `{ ["mod:stone"] = { {x, y, z}, ... }, ... }`. Integer
    coordinates. Count of a name is `#result.nodes[name]`.
  - `counts_only`: `{ ["mod:stone"] = 12, ... }` (a number, not a
    position list). Count of a name is `result.nodes[name] or 0`.
- `groups`: `{ ["group:tree"] = 4, ... }` keyed by the query string as
  given. Requested groups appear even at 0.
- `positions`: present only if `all_positions` is true and
  `counts_only` is not. A list of every hit in scan order. Each
  `{x, y, z}` is the **same table** as in `result.nodes[name]`, not a
  copy.

Extra `stats` fields: `scanned`, `matches`, `skipped`, and `error` when
`result` is `nil`.

## Options (`args`)

| Field | Default | Notes |
| --- | --- | --- |
| `minp` | required | `{x, y, z}` |
| `maxp` | required | `{x, y, z}` |
| `nodenames` | required | a node/group name, or a list of such. |
| `all_positions` | `false` | if true, `result.positions` is a flat list of every hit. Each entry is the same table already stored under `result.nodes`. Ignored when `counts_only` is true. |
| `counts_only` | `false` | if true, the callback gets counts only: `result.nodes[name]` is a number, `groups` is unchanged, and no position tables are stored or returned. |

# cpathfind.find_nodes_in_area_under_air

Signature: `job_id, err = cpathfind.find_nodes_in_area_under_air(args, on_done, userdata)`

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

Same as `find_nodes_in_area`, except a wanted node counts only when the
node at `(x, y+1, z)` is air. That node one above is read even when it
sits above `maxp`; the size limit is still the node box, not the extra
row.

This is not `core.find_nodes_in_area_under_air`: it returns grouped
`nodes` / `groups` / optional `positions` (not a flat position list), it
supports `counts_only`, and missing mapblocks are loaded through the map
cache. The engine also skips nodes that **are** air; this API does not —
if `"air"` is in `nodenames`, stacked air matches.

Same options and extra `stats` fields as `find_nodes_in_area`.

# cpathfind.find_nodes_adjacent

Signature: `job_id, err = cpathfind.find_nodes_adjacent(args, on_done, userdata)`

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

Same as `find_nodes_in_area`, except a wanted node counts only when
**any** of its six face neighbors (east/west, up/down, north/south, no
diagonals) matches `nearby`. One matching neighbor is enough. Neighbors
are read even when they sit outside `minp`/`maxp`; the size limit is
still the node box, not the extra layer around it.

`result.groups` is keyed from `nodenames` only. Nearby `group:` queries
are a yes/no test, not counted groups.

`nearby` is required (same type as `nodenames`: a node/group name or list of
such names). Missing or wrong-type
`nearby` is API misuse. An empty `nearby` list (or all unknown names)
still yields the result table with no hits, not `nil`.

Same extra `stats` fields as `find_nodes_in_area`.

# cpathfind.find_walkable_surfaces

Signature: `job_id, err = cpathfind.find_walkable_surfaces(args, on_done, userdata)`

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

Find walkable floors that have valid body space above them. This is not
a find-nodes job: there is no `nodenames` filter and the callback is not
`nodes` / `groups`. A hit is a walkable floor **P** in the area whose
standing node `(P.x, P.y+1, P.z)` has enough empty space for a body of
the given size. The returned positions are the floors, not the standing
nodes.

`result` is `nil` on API misuse (area too large), otherwise:

- `positions`: a list of `{x, y, z}` floor nodes in scan order.
  Integer coordinates. Empty if nothing matched.

Body size may load mapblocks outside the area (`+X`/`+Z` by
`path_xz - 1`, `+Y` by `path_height`) so the body-space check never
misses a required block. The size limit is still the node box.

Jump, drop, climb, flying, diagonals, `avoid_positions`, and `pass_doors`
are ignored.

Extra `stats` fields: `scanned`, `matches`, `skipped`, and `error` when
`result` is `nil`.

## Options (`args`)

| Field | Default | Notes |
| --- | --- | --- |
| `minp` | required | `{x, y, z}` |
| `maxp` | required | `{x, y, z}` |
| `path_height` | `1` | body cells above the floor, integer `1..16` |
| `path_xz` | `1` | footprint width/depth, integer `1..16` |
| `dangerous_paths` | `false` | allow liquid / hurt as floor or body |

# cpathfind.find_clusters

Signature: `job_id, err = cpathfind.find_clusters(args, on_done, userdata)`

```lua
local job_id, err = cpathfind.find_clusters({
	minp = {x = 0, y = 0, z = 0},
	maxp = {x = 15, y = 15, z = 15},
	nodenames = {"default:stone", "group:tree"},
	min_size = 2,
	max_size = 64,
}, function(result, user, stats)
	if not result then
		-- stats.error
		return
	end
	-- #result.positions
	-- result.clusters[1].count and result.clusters[1].centroid
	-- result.clusters[1][1] .. [count] are the members
	-- result.clusters[1][1] == a table in result.positions
end, userdata)
```

Group named nodes in an area into clusters of nodes that touch on a face
(not only a corner or edge), then filter (for example by minimum or
maximum size).
This job returns every match and every cluster that survives the filter.
Mixed nodenames in one query are treated as one group: for example, if you
search both `default:dirt_with_grass` and `default:dirt`, clusters will contain
both. `group:leaves` will find clusters of any leaf type.

`result` is `nil` on API misuse (bad `nodenames`, area too large),
otherwise:

- `positions`: a list of every matching node in scan order, including
  members of clusters dropped by `min_size` or `max_size`. Integer
  coordinates. Omitted when `counts_only` is true.
- `clusters`: a list with no gaps. IDs are 1..N in the order clusters
  were first found, after filtering. `#result.clusters` is the surviving
  count. Each entry is one table used two ways: a dense 1-based array
  of members, and named fields on that same table.
  - Array: `result.clusters[id][1]` through `[count]` are the `{x, y, z}`
    member tables, the same objects as in `result.positions`.
    `#result.clusters[id]` equals `result.clusters[id].count`. Walk
    members with integer keys `1` .. `count`. A loop over every field
    also sees `count` and `centroid`.
  - Named fields: `count` (member count) and `centroid` (`{x, y, z}`
    integer cell nearest the cluster average; always a member).
    `centroid` is the same table as that member in the array.
  - `counts_only`: no numbered members and no `result.positions`. The
    cluster table has only `count` and `centroid`.

Extra `stats` fields: `scanned`, `matches`, `skipped`, `clusters`, and
`error` when `result` is `nil`.

## Options (`args`)

| Field | Default | Notes |
| --- | --- | --- |
| `minp` | required | `{x, y, z}` |
| `maxp` | required | `{x, y, z}` |
| `nodenames` | required | a node/group name, or a list of such. |
| `counts_only` | `false` | if true, omit `result.positions` and cluster member lists; each cluster still has `count` and `centroid`. |
| `min_size` | `1` | drop clusters with fewer members than this. Integer `1..2^32-1`. |
| `max_size` | `2^32-1` | drop clusters with more members than this. Integer `1..2^32-1`. Omit for no upper bound. |

# cpathfind.find_visible_from

Signature: `job_id, err = cpathfind.find_visible_from(args, on_done, userdata)`

```lua
local job_id, err = cpathfind.find_visible_from({
	minp = {x = 0, y = 0, z = 0},
	maxp = {x = 15, y = 15, z = 15},
	nodenames = {"mod:radioactive", "group:stone"},
	target = player:get_pos(),
	want_names = true,
	face_rays = true,
}, function(result, user, stats)
	if not result then
		-- stats.error
		return
	end
	-- result.positions[i] and result.names[i] ("mod:node", not "group:stone")
end, userdata)
```

Find named nodes in an area that have a clear collision line to
`target`. This is not `core.raycast`: no objects, no selection boxes.
Walkable nodes block. Non-walkable nodes (air, plants, liquids) do not.
With `liquids`, non-walkable liquids block (full cube if the node has
no collision boxes). Custom collision boxes only block if the ray hits
a box; a miss passes through. Connected nodeboxes use the post
(`fixed`) only. By default the matched node is not tested against
itself. With `face_rays`, it is.

`open_nodes` and `closed_nodes` override that occupancy for listed CIDs
(same string or list shape as `nodenames`; unknown names are skipped).
Open continues through a walkable node. Closed occludes a non-walkable
node (collision boxes, or a full cube if the node has none). If a CID
is in both, open wins. With `liquids`, liquids still occlude unless
they appear in `open_nodes`. These lists apply to the raycast, not the
nodenames scan. When either list has at least one known CID, Extra
occupancy and mip skip are ignored and each ray walks every voxel.

`target` keeps fractional coordinates (player eye or feet). `minp` and
`maxp` are integer node positions.

`result` is `nil` on API misuse (bad `nodenames`, area too large),
otherwise:

- `positions`: matching nodes that can see `target`, in scan order.
  Integer coordinates. Empty if nothing matched.
- `names`: present only if `want_names` is true. `result.names[i]` is
  the registered nodename (`mod:node`) of `result.positions[i]`. Group
  queries still yield the node's own name, not the group string. Same
  length as `positions`.

Extra `stats` fields: `scanned`, `matches`, `skipped`, `candidates`, and
`error` when `result` is `nil`.

## Options (`args`)

| Field | Default | Notes |
| --- | --- | --- |
| `minp` | required | `{x, y, z}` |
| `maxp` | required | `{x, y, z}` |
| `nodenames` | required | a node/group name, or a list of such. |
| `target` | required | `{x, y, z}` float world position |
| `want_names` | `false` | if true, `result.names[i]` is the registered nodename of `result.positions[i]`. |
| `face_rays` | `false` | if true, each candidate emits rays from faces that can see `target` (at most three). The candidate itself can occlude. |
| `liquids` | `false` | if true, non-walkable liquids occlude. Collision occupancy, not selection boxes. |
| `open_nodes` | omit | node/group names that never occlude. Extra/mips ignored if this or `closed_nodes` has a known CID. |
| `closed_nodes` | omit | node/group names that always occlude (collision boxes, or a full cube). Open wins if a CID is in both. |

# cpathfind.bulk_raycast

Signature: `job_id, err = cpathfind.bulk_raycast(args, on_done, userdata)`

```lua
local job_id, err = cpathfind.bulk_raycast({
	rays = {x1, y1, z1, dx1, dy1, dz1, x2, y2, z2, dx2, dy2, dz2},
	distance = 64,
}, function(result, user, stats)
	if not result then
		-- stats.error
		return
	end
	-- #result.distances == number of rays
	-- result.distances[i] < 0 is a miss
end, userdata)
```

```lua
cpathfind.bulk_raycast({
	position = {x = 0, y = 1.5, z = 0},
	rays = {dx1, dy1, dz1, dx2, dy2, dz2},
	distance = 64,
}, on_done, userdata)
```

```lua
cpathfind.bulk_raycast({
	position = {x = 0, y = 1.5, z = 0},
	rays = {dx1, dy1, dz1, dist1, dx2, dy2, dz2, dist2},
	skip_start = true,
	want_cids = true,
	liquids = true,
}, on_done, userdata)
```

```lua
cpathfind.bulk_raycast({
	directions_are_positions = true,
	rays = {x1, y1, z1, x2, y2, z2, x3, y3, z3, x4, y4, z4},
}, on_done, userdata)
```

```lua
cpathfind.bulk_raycast({
	position = {x = 0, y = 1.5, z = 0},
	directions_are_positions = true,
	rays = {x2, y2, z2, x3, y3, z3},
}, on_done, userdata)
```

Trace many rays at once. Walkable nodes block. Non-walkable nodes
(air, plants, liquids) do not. With `liquids`, non-walkable liquids
block (full cube if the node has no collision boxes). Custom collision
boxes only block if the ray hits a box; a miss passes through.
Connected nodeboxes use `fixed` only. The start node is occupancy-tested
unless `skip_start` is true.

`open_nodes` and `closed_nodes` override that occupancy for listed CIDs
(same string or list shape as find-nodes `nodenames`; unknown names are
skipped). Open continues through a walkable node. Closed occludes a
non-walkable node (collision boxes, or a full cube if the node has
none). If a CID is in both, open wins. With `liquids`, liquids still
block unless they appear in `open_nodes`. When either list has at least
one known CID, Extra occupancy and mip skip are ignored and each ray
walks every voxel.

`rays` is a dense 1-based number array. Length must be a multiple of the
stride. Packing depends on which args you set (`position` is a `{x, y,
z}` float origin for every ray; `distance` is a shared Euclidean max in
node units; omit `distance` to pack a per-ray max at the end of each
ray):

- omit `position`, set `distance` — stride 6: `x, y, z, dx, dy, dz`
- set `position`, set `distance` — stride 3: `dx, dy, dz`
- omit `position`, omit `distance` — stride 7: `x, y, z, dx, dy, dz, d`
- set `position`, omit `distance` — stride 4: `dx, dy, dz, d`

With `directions_are_positions`, packed `dx, dy, dz` is a world
endpoint. Max travel is `|endpoint − origin|` (the same role as a
packed per-ray `d`). `distance` is unused: not a cap and not a stride
switch. Packed per-ray `d` is not part of this packing:

- omit `position` — stride 6: `x1, y1, z1, x2, y2, z2`
- set `position` — stride 3: `x2, y2, z2`

Coincident points are a miss (`distances[i] < 0`).

A packed per-ray `d` must be finite and `> 0`. An empty `rays` list
succeeds with `result.distances = {}`.

`result` is `nil` on API misuse (sum of max travels over 150000000),
otherwise a table of named fields:

- `distances`: a dense 1-based array field, one entry per input ray, in
  the same order. Index `i` is the ray id. `#result.distances` equals
  the number of rays. A miss is any value `< 0` , including reaching
  that ray's max with no collider. Hitting exactly at the max is a hit.
  A hit at the origin is `0`. With `skip_start`, origin-in-solid is not
  a hit; the ray continues and a later voxel may still hit. For
  `d >= 0`, the hit position is `start + (dir / |dir|) * d`. With
  `position`, `start` is that point. If you already passed a unit
  direction, that is `start + dir * d`. With `directions_are_positions`,
  `dir` is `endpoint − start`.
- `cids`: present only if `want_cids` is true. Same length as
  `distances`. `result.cids[i]` is `-1` on a miss, otherwise the
  snapshot content id of the node that blocked ray `i`. Content ids
  are never negative.

Extra `stats` fields: `scanned`, `matches`, and `error` when `result`
is `nil`.

## Options (`args`)

| Field | Default | Notes |
| --- | --- | --- |
| `rays` | required | dense number array; stride and packing as above |
| `position` | omit | shared `{x, y, z}` float origin |
| `distance` | omit | shared max travel, finite and `> 0`. Unused when `directions_are_positions` is true. |
| `directions_are_positions` | `false` | if true, packed `dx, dy, dz` is a world endpoint. Max travel is `|endpoint − origin|`. |
| `skip_start` | `false` | if true, each ray skips its start voxel and keeps marching. |
| `want_cids` | `false` | if true, `result.cids[i]` is the snapshot content id of the hit, or `-1` on a miss. |
| `liquids` | `false` | if true, non-walkable liquids block. Collision occupancy, not selection boxes. |
| `open_nodes` | omit | node/group names that never block. Extra/mips ignored if this or `closed_nodes` has a known CID. |
| `closed_nodes` | omit | node/group names that always block (collision boxes, or a full cube). Open wins if a CID is in both. |

# Map cache

```lua
local vm = minetest.get_voxel_manip()
vm:read_from_map(minp, maxp)
cpathfind.push_blocks(vm)

cpathfind.drop_blocks({
	{x = 0, y = 0, z = 0},
})
```

A cache of 16×16×16 mapblock snapshots that lasts until the server
stops. Jobs read this cache and pause whenever a block they need is
missing. (The cache and supporting Lua-side mod code is responsible for
fetching blocks from the server.) These APIs fill the cache ahead of
time or drop entries.

If the map cache is modified while a job holds a snapshot of its blocks,
that job continues to use its existing snapshot until completion.

## `cpathfind.push_blocks`

Signature: `ok, err = cpathfind.push_blocks(vm)`

```lua
-- Requires vm:read_from_map() first!
local ok, err = cpathfind.push_blocks(vm)
```

Copies __every__ complete 16×16×16 mapblock in `vm` into the cache.
There is no mapblock-position argument; extra VoxelManip coverage is
copied, not ignored. A later copy of the same mapblock replaces the
previous snapshot.

`vm` is an engine VoxelManip. `VoxelManip:read_from_map` always covers
complete mapblocks (one node still yields volume 4096). If the extents
are not aligned to mapblocks, this __throws a Lua error__. An empty
VoxelManip does nothing.

### Returns

- `true`: inserted (or nothing to insert).
- `nil, "cpathfind: not loaded"` — compiled library missing.

A malformed `vm` __throws a Lua error__.

## `cpathfind.evict_blocks`

Signature: `ok, err = cpathfind.evict_blocks()`

```lua
local ok, err = cpathfind.evict_blocks()
```

Drops cache entries whose last access time is older than
`cpathfind.MAPCACHE_TIMEOUT` seconds (default **1800**, 30 minutes;
minimum 60). Jobs that are still running keep their block snapshots
until they are done with them.

The mod already runs this every 60s (via `minetest.after`). Changing
the timeout takes effect on the next restart.

### Returns

- `true`
- `nil, "cpathfind: not loaded"` — compiled library missing.

## `cpathfind.drop_blocks`

Signature: `ok, err = cpathfind.drop_blocks(positions)`

```lua
local ok, err = cpathfind.drop_blocks(positions)
```

Erases those mapblocks immediately. `positions` is a list of `{x, y, z}`
__mapblock__ coordinates (node coordinates divided by 16, rounding
down; node `-1` is block `-1`) from `-32768` to `32767`. Fractional
parts are cut toward zero. These are not node coordinates;
`core.get_position_from_hash` on `register_on_mapblocks_changed` hashes
is already a mapblock position.

An empty list does nothing. A list with a missing index stops at the
first gap.

The mod already drops dirty blocks from the engine's
`register_on_mapblocks_changed`. It is unlikely you will ever need to use this.

### Returns

- `true`
- `nil, "cpathfind: not loaded"` — compiled library missing.

Bad types or out-of-range values __throw a Lua error__.
