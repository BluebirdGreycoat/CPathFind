# bulk_raycast follow-ups

`cpathfind.bulk_raycast` already traces many independent rays on the
worker and returns hit distances. That is enough packing for a caller
that currently fires a fan of engine `Raycast` calls on the server
thread (shared origin, mixed max distances, later cache the last
result).

It is not yet a replacement for engine `Raycast(pos1, pos2, objects,
liquids)` obstacle queries. The gaps below are library work. Update
`API.md` in the same PR as each behavior change. `find_visible_from`
default stays walkable collision LoS; both jobs take `liquids`.

Current contract (keep unless a TODO says otherwise):

- Walkable nodes block. Air, plants, and liquids do not.
- Custom collision boxes only block if the ray hits a box. Connected
  nodeboxes use `fixed` only.
- No objects. No selection boxes.
- The start node is occupancy-tested unless `skip_start`. A hit at the
  origin is `0`.
- Extra occupancy and nested Open skip are `WalkableBoxes` unless
  `liquids` is on, then Extra `liquids` occupancy (`walkable | liquid`).
- `kCidLiquid` is already on `CidLibrary`. Pathfinding uses it
  (`dangerous_paths`). Raycast jobs hit liquids only with `liquids`.
- `want_cids` fills `result.cids` with snapshot content ids (`-1` on a
  miss).
- `open_nodes` / `closed_nodes` override occupancy for those CIDs.
  Extra and mips are ignored when either list has a known CID.

# Liquids occupancy

Engine `Raycast` with `liquids = true` treats `liquidtype ~= "none"` as
pointable even when the node is `walkable = false` and
`pointable = false`. Water and flowing lava are the usual cases. A
walkable liquid (some lava sources) already occludes today.

`MapBlockExtra` has two `OccupancyMips` grids. `walkable` is
`WalkableBoxes` (non-walkable liquids are Skip / Open). `liquids` is
`WalkableOrLiquidBoxes` (`kCidWalkable | kCidLiquid`). Nested DDA
picks one. Do __not__ reclassify the walkable Extra so liquids are
Solid.

`bulk_raycast` and `find_visible_from` take `liquids` (default off).
A non-walkable liquid with no collision boxes is a full cube. Still
collision occupancy, not selection boxes.

Done:

- [x] Job option (default off) so bulk_raycast and find_visible_from
      can hit liquids.
- [x] Occupancy that classifies `kCidWalkable` or `kCidLiquid` as a
      collider, without changing walkable-only Extra used by LoS.
- [x] Nested Open-skip that uses liquids occupancy when the option is
      on. Dual occupancy+mip grids on the same Extra sidecar.
- [x] `API.md`: liquids block when the option is on. Still collision
      boxes, not selection boxes. Still no objects.

# Open / closed CID overrides

`open_nodes` / `closed_nodes` are optional nodename lists on
`bulk_raycast` and `find_visible_from`. Translate runs on the worker.
Open skips; closed collides (boxes, or a full cube); open wins if a CID
is in both. Base walkable / liquids occupancy still applies to other
CIDs. Extra occupancy and nested mips are stripped when either list has
at least one CID.

Done:

- [x] Job options `open_nodes` / `closed_nodes` (omit/nil none).
- [x] `OverrideBoxes` occupancy; Extra-null when either list has CIDs.
- [x] `API.md`: open continues, closed occludes, open wins, Extra/mips
      ignored when either list has a known CID.

# Skip the start voxel and continue

Engine callers skip the voxel that contains `pos1` (and a hit whose
intersection is at the origin) so a start slightly inside a solid does
not report distance 0, then they keep marching.

Bulk_raycast occupancy-tests the start node and stops at `0`. Treating
`d == 0` as a miss is not the same: the next node can still be a real
hit.

`ray_clear` / `find_visible_from` already take a skip voxel.
`ray_march` / `ray_march_nested` take an optional skip voxel.
`bulk_raycast` `skip_start` (default off) skips each ray's start voxel
and keeps marching.

Done:

- [x] Job option (default off, so current origin-hit-is-0 stays) that
      skips each ray's start voxel and continues. A later voxel may
      still hit. Prefer skip-and-continue over dropping `d == 0`.
- [x] With shared `position`, every ray shares that start voxel. With
      per-ray origins, skip that ray's start voxel.
- [x] `API.md`: start node is occupancy-tested unless this option is
      on; then origin-in-solid is not a hit.

# Hit identity

Distances reconstruct a hit point: `start + (dir / |dir|) * d`. Callers
that need the node (lava group, node name) can `get_node` that point on
the server thread. That read is live map, not the job snapshot, and a
face hit can floor into the leaving voxel or the entering one.

`bulk_raycast` `want_cids` (default off) fills `result.cids`, same
length as `distances`. `-1` is a miss; otherwise the snapshot content
id (`param0`) of the occupying node. Content ids are never negative.

Done:

- [x] Optional parallel array on the result (CID) for each hit. Misses
      use sentinel `-1`. Snapshot-correct, no extra `get_node`.
- [x] `API.md`.

Not required to start replacing engine obstacle rays once liquids
exist.

# Packed endpoints

Engine `Raycast(pos1, pos2, ...)` is a point pair. Callers that already
have endpoints should not have to subtract them into direction vectors
and a max travel.

`bulk_raycast` `directions_are_positions` (default off) treats packed
`dx, dy, dz` as a world endpoint. Max travel is `|endpoint − origin|`.
Shared `position` still packs only the endpoints. `distance` is unused.

Done:

- [x] Job option (default off) so packed dirs are world positions.
      Coincident points stay a miss. `API.md`.

# Out of scope

- Objects. Engine `objects = true` is unused if the iterator only keeps
  `type == "node"`.
- Selection boxes. Collision occupancy is the obstacle model. Pointable
  non-walkable nodes (plants, signs) block engine rays and will not
  block this job. That is intended.
- Making bulk_raycast synchronous. Callers cache the last result.
