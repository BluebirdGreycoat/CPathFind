# CPathFind

![A found path highlighted as red particles.](cpathfind.png)

CPathfind is a native pathfinding worker for a Luanti (Minetest) server.
Other mods call `cpathfind.find_path` and get a callback later. The search
itself runs on worker threads inside a native C++ library (`cpathfind.so`
on Linux), so a long query does not block the server step the way
`core.find_path` does.

It can run `Dijkstra`, `A*`, or `Bidirectional A*` over a cached copy of the
map. Jump, drop, climb, flying, diagonals, and body size are options on
the request. Client details live in [API.md](API.md).

This is not a drop-in replacement for the engine pathfinder. The Lua call
shape, algorithms, and map handling are different, and the binary is tied
to the Luanti you compiled.

To get a dedicated server running, start at [Quickstart](#quickstart).

## Who This Mod Is For

- Server operators who **compile their own Luanti engine** from source and
  run that binary.
- Operators who still have that **same source tree** on the host (the
  headers that produced the running `luanti` / `luantiserver`).
- Operators who can edit the host `minetest.conf` and add `cpathfind` to
  `secure.trusted_mods`.
- Games that need pathfinding algorithms that can be used frequently while
  producing a minimum of lag.

You will need a C++23 compiler (`g++`), GNU make, bash, LuaJIT headers
(`pkg-config luajit`), and Boost.Context (`libboost_context`). For obvious
reasons, you also need Linux.

## Who This Mod Is Not For

- Players. Nothing here is a player-facing item or node.
- A ContentDB install. There is no portable prebuilt library that works on every
  Luanti.
- Distro or downloaded Luanti binaries **without** matching engine
  headers. If you cannot point the build at the source of *this* server
  binary, do not expect host-layout ingest to be safe.
- Windows or other hosts that do not load Linux shared libraries. The
  build is bash + `g++ -shared`.
- Operators who cannot use `secure.trusted_mods`. Without an insecure
  environment the native library never loads.

## Quickstart

These are the minimum steps after you download or git-clone this mod.
They assume a Linux host and a Luanti binary you compiled
yourself. Later sections cover defaults, autobuild, and the probe.

**1. Install build packages.** You need a C++23 compiler (`g++`), GNU Make,
bash, `pkg-config`, LuaJIT headers, and Boost.Context. On Debian/Ubuntu:

```bash
sudo apt install g++ make pkg-config libluajit-5.1-dev libboost-context-dev
```

**2. Keep the engine source tree** that produced the running `luanti` /
`luantiserver` binary on this host. Autobuild compiles against those
headers.

**3. Put the mod in the server's `mods/` folder.** The directory must contain
`mod.conf` and `init.lua` (like so: `mods/cpathfind/mod.conf`).

**4. Edit host `minetest.conf`.** Add `cpathfind` to `secure.trusted_mods`
and point autobuild at the engine source:

```
secure.trusted_mods = cpathfind
cpathfind.ENGINE_ROOT = /path/to/your/luanti/source
```

`cpathfind.BOOST_INCLUDE` and `cpathfind.BOOST_LIBDIR` are needed only
when the host does not match the Makefile defaults (`/usr/include` and
`/usr/lib/x86_64-linux-gnu`). See [minetest.conf](#minetestconf).

**5. Start the dedicated server.** On first process load, if the mod is
trusted, autobuild compiles into the world tree and loads
`$worldpath/bin/cpathfind.so`. You do not need to run `build.sh`
yourself. Success looks like this in the server log:

```
[cpathfind] native library loaded.
```

**6. Confirm once in-game** with the `server` privilege:

```
/cpathfind_vmanip
```

A good result is `OK host_layout=true` and `get_data match`. If you see
`host_layout=false`, `cpathfind.ENGINE_ROOT` did not point at the
headers for this server; fix the path and restart. See
[Confirming a working build](#confirming-a-working-build).

A failed autobuild leaves the module unloaded (`cpathfind.find_path` returns
`"cpathfind: not loaded"`). Check `trusted_mods`, `cpathfind.ENGINE_ROOT`,
and the log line `[cpathfind] native build failed.`

## Build Environment

This mod was developed on **Linux x86_64**: `g++` with `-std=c++23`, GNU Make,
bash, and glibc. The native module is built as a shared
library (`g++ -shared -pthread -fPIC`). LuaJIT 2.1 headers come from
`pkg-config luajit`. Boost.Context is the distro library at
`/usr/lib/x86_64-linux-gnu`. That's my host env, and thus, probably
won't be correct for you. You will need to adjust the build knobs listed under
[Environment Variables](#environment-variables).

There is currently **no Windows port**. There is no MSVC or MinGW build path at
this time. I do not own a Windows machine and am unable to provide a build path
for Windows.

## Environment Variables

GNU Make reads these from the process environment (`?=` in the Makefiles).
CLI / development builds use that environment. Autobuild inherits it too,
then `build.sh` applies `cpathfind.ENGINE_ROOT`, `cpathfind.BOOST_INCLUDE`,
and `cpathfind.BOOST_LIBDIR` from host `minetest.conf` if set (see
[minetest.conf](#minetestconf)). Those three override the same-named
environment variables. Other knobs still require the process environment.

- **`ENGINE_ROOT`** — Luanti source tree that produced the running
  binary. `host_probe` compiles against `src/voxel.h` and
  `src/script/lua_api/l_vmanip.h` under this path. Default:
  `/mnt/files/public/luanti`. You will certainly need to override this.
  Autobuild: prefer `cpathfind.ENGINE_ROOT` in `minetest.conf`.
- **`BOOST_INCLUDE`** — Boost headers. Default: `/usr/include`.
  Build script `build.sh` exports this default if the variable is unset.
  Autobuild: `cpathfind.BOOST_INCLUDE` in `minetest.conf`.
- **`BOOST_LIBDIR`** — directory containing `libboost_context`. Default:
  `/usr/lib/x86_64-linux-gnu`. Script `build.sh` exports this default if unset.
  Autobuild: `cpathfind.BOOST_LIBDIR` in `minetest.conf`.
- **`BOOST_CONTEXT_LIB`** — linker `-l` name. Default: `boost_context`.
- **`CXX`** — C++ compiler. Default: `g++`.
- **`CXXFLAGS`** — compiler flags. Default for the library:
  `-fPIC -O2 -std=c++23 -pthread`. Default for `host_probe`:
  `-std=c++23 -O0 -Wno-invalid-offsetof -Wno-cpp`.
- **`CPPFLAGS`** (probe) — default `-DMT_BUILDTARGET=2` plus `-I` paths
  under `ENGINE_ROOT`. The library Makefile (`src/Makefile`) appends
  `-MMD -MP` and `-I$(CPATHFIND_INCLUDEDIR)` to whatever `CPPFLAGS` is
  already set.
- **`CPATHFIND_BINDIR`** — where the library (`cpathfind.so`) is written.
  Default (no-arg CLI): `cpathfind/bin`. Autobuild
  (`build.sh "$worldpath"`) sets this to `$worldpath/bin`.
- **`CPATHFIND_BUILDDIR`** — object files and the `host_probe` binary.
  Default (no-arg CLI): `src/` for the library, `src/deps/` for the probe.
  Autobuild sets this to `$worldpath/build`.
- **`CPATHFIND_INCLUDEDIR`** — generated `vmanip_layout.hpp`. Default
  (no-arg CLI): `src/deps`. Autobuild sets this to `$worldpath/include`.

## minetest.conf

Autobuild reads these host `minetest.conf` keys (same names as the
environment variables, prefixed with `cpathfind.`):

```
cpathfind.ENGINE_ROOT = /path/to/your/luanti/source
cpathfind.BOOST_INCLUDE = /usr/include
cpathfind.BOOST_LIBDIR = /usr/lib/x86_64-linux-gnu
```

The mod passes them as `NAME=VALUE` arguments to `build.sh`, which
exports them and **overrides** any inherited environment. You do not
need to change the server process environment for these three. Empty
or missing keys are omitted; `build.sh` and the Makefiles keep their
defaults (see [Environment Variables](#environment-variables)).

`BOOST_INCLUDE` and `BOOST_LIBDIR` are optional if the Makefile
defaults match the host. `ENGINE_ROOT` almost always needs a real
path.

Other knobs (`CXX`, `CXXFLAGS`, `BOOST_CONTEXT_LIB`, `CPATHFIND_*`)
still come from the process environment. CLI / development builds do
not read `minetest.conf`; prefix those commands with env vars as
before.

The library's worker thread pool size is `cpathfind.THREAD_COUNT`
(default **2** if not set). Changing it requires a restart.

```
cpathfind.THREAD_COUNT = 2
```

Unused map-cache blocks older than `cpathfind.MAPCACHE_TIMEOUT` seconds
are dropped (default **1800**, 30 minutes). Values below 60 are raised to
60. Changing it requires a restart.

```
cpathfind.MAPCACHE_TIMEOUT = 1800
```

## Building

`build.sh` always runs `host_probe` (`make -C src/deps`) and then the
library (`make -C src`). Where those artifacts land depends on whether
the server invoked the script or you did.

For autobuild, set `cpathfind.ENGINE_ROOT` (and the Boost paths if
needed) in host `minetest.conf` (see [minetest.conf](#minetestconf)).
CLI builds still prefix env vars (see
[Environment Variables](#environment-variables)). Changing the library
on disk is not enough: fully **exit the Luanti process** and start it
again so the new library is mapped.

### Server's Autobuild

On first load of the process, if `cpathfind` is in `secure.trusted_mods`, the
mod runs:

```bash
bash cpathfind/build.sh "$worldpath" [ENGINE_ROOT=...] [BOOST_INCLUDE=...] [BOOST_LIBDIR=...]
```

The worldpath argument switches output to the **world** tree (the game
mods directory may be read-only):

- `$worldpath/bin/cpathfind.so` — the native library `loadlib`s
- `$worldpath/include/vmanip_layout.hpp` — generated probe header
- `$worldpath/build/` — object files and the `host_probe` binary

The autobuild is silent when Make considers the library current; you only
see compiler lines when something actually rebuilds. A failed build
leaves the native module unloaded (`cpathfind.find_path` returns
`"cpathfind: not loaded"`).

The optional `NAME=VALUE` arguments come from `cpathfind.*` keys in
host `minetest.conf` (see [minetest.conf](#minetestconf)). Autobuild
still inherits the **server process environment** for `CXX`,
`CXXFLAGS`, and the rest (see
[Environment Variables](#environment-variables)). Luanti conf values for the
three path keys override that environment. The running binary does
not automatically discover the engine's source tree. If engine headers are
missing or can't be found at the path you provided, `host_probe` writes the
no-layout stub and ingest falls back to Lua `get_data` (see below).

After you change C++ sources, restart the server. Autobuild runs again on
that next start and `loadlib`s the new world-path library.

#### Why Autobuild

I chose this build system for **quick iteration**, so I wouldn't have to
deal with an install pipeline while developing this library. I just edit C++
under `src/`, restart Minetest, and I can test right away. Autobuild compiles
those sources into the world tree and `loadlib`s the new library. This adds to
the server's startup time if the library is not built yet; if make considers
that the library is already built, the increase to startup time is negligible.

### Development Build

A CLI run with **no** world argument stays next to the sources. Prefix
it with `ENGINE_ROOT` (and any other overrides from
[Environment Variables](#environment-variables)):

```bash
ENGINE_ROOT=/path/to/your/luanti/source bash cpathfind/build.sh
```

That writes the library at `cpathfind/bin/cpathfind.so`, objects
under `src/`, and `src/deps/vmanip_layout.hpp` plus `src/deps/host_probe`.
Use this to compile without starting Luanti, or to refresh the layout
header after an engine checkout.

If you compile without using the `build.sh` script, remember not to skip the
probe step. `make -C cpathfind/src` alone does not generate
`vmanip_layout.hpp`. To force the probe against a new engine tree:

```bash
ENGINE_ROOT=/path/to/your/luanti/source make -C cpathfind/src/deps clean all
bash cpathfind/build.sh
```

A development library is **not** what a running server loads. In-game
still uses `$worldpath/bin/cpathfind.so` from autobuild. After an in-tree
rebuild, restart the server so autobuild compiles into the world `bin/`
and remaps the library.

### How To Get A Clean Build

You need to manually delete all build artifacts inside `bin/`, `build/` and
`include/` from the world-directory. The makefile's clean command only cleans
files from the mod's source tree, NOT the world directory.

## How `host_probe` Works

Luanti has no C API that hands a loadable module the VoxelManip node
array. Lua `VoxelManip:get_data()` builds a table of one integer per
node. That is fine for small tools and *probably* too slow for bulk map ingest.

`host_probe` is a **separate small program** (`src/deps/host_probe.cpp`).
It is **not** linked into the main mod library.

1. `build.sh` runs `make -C src/deps` first, then builds the library.
2. If the tree in `ENGINE_ROOT` has `src/voxel.h`,
   `src/script/lua_api/l_vmanip.h`, and `src/map.h` (see
   [minetest.conf](#minetestconf) and
   [Environment Variables](#environment-variables)), the probe is compiled
   **against those headers**. You must use the same compiler chain you
   used to build the server. Additionally, `cpathfind` expects C++23.
3. It measures `sizeof` / `offsetof` (VoxelManip userdata →
   `LuaVoxelManip*` → `MMVManip*` / `VoxelManipulator` → `m_data`, plus
   MapNode and VoxelArea fields). It does **not** construct engine
   objects or call their methods.

   Some safety-net `static_assert`s refuse to
   compile if `MMVManip` no longer shares `VoxelManipulator` member offsets, if
   `vm` / `m_data` / `m_flags` are no longer raw pointers, or if
   `MapNode` / `v3s16` layout no longer matches the memcpy path.
4. It writes `vmanip_layout.hpp`. The library includes that generated
   header only — not Luanti’s own headers — and `memcpy`s the node
   array when it gets a VoxelManipulator at runtime.
5. If those engine headers are missing, the Makefile writes a stub with
   `CPATHFIND_HAVE_HOST_LAYOUT 0`. Ingest then falls back to Lua
   `get_data` (correct, but probably slower).

That is why a self-compiled engine matters: the probe has to see the
**same C++ layout** the running server was built with.

### Caveats

- This is an **unofficial C++ layout ABI**. Luanti does not promise
  VoxelManip offsets to mods. A real engine C export of `m_data` would
  replace this workaround. (Hint, hint!)
- **The built library is ABI-compatible only with the server it compiled
  against.** A binary built against
  engine commit A is not safe on engine commit B, or on a binary built
  with a different compiler, libstdc++, or ABI.
- Wrong offsets do not fail politely. You can crash the process or
  ingest garbage map, or worse, produce nasal demons. After an engine rebuild,
  run the probe again, rebuild the library, and restart Luanti. Then confirm
  once in-game with `/cpathfind_vmanip` (see
  [Confirming a working build](#confirming-a-working-build)).
- `offsetof` on these types is a GCC/Clang extension. The probe is not
  a portable C++ standard-layout dump. The `static_assert`s catch a
  virtual base or extra leading base on `MMVManip`, and member-type
  changes the peek would misread. They do not catch a Lua userdata ABI
  change or a compiler mismatch with the running server.
- The engine source tree is not discovered from the running binary; set
  `cpathfind.ENGINE_ROOT` in `minetest.conf` or `ENGINE_ROOT` in the
  process environment (see [minetest.conf](#minetestconf) and
  [Environment Variables](#environment-variables)). If autobuild sees no
  headers, you silently get the Lua fallback rather than a matching peek.
- Any change to the C++ source code needs a full process restart.
- Do not copy the library (`cpathfind.so`) from another machine or
  another Luanti build and expect host-layout ingest to be valid.

## Confirming A Working Build

`/cpathfind_vmanip` is a **one-shot smoke test** of the VoxelManip
snapshot copy against the running server. It is a test command for
**server operators** who have compiled this library against the system's Luanti
headers.

Run it **once** after the native library first loads, standing in the
world, with the `server` privilege. Run it again after you rebuild the
engine or the library, to make sure nothing broke.

### What It Promises

With `host_layout=true`, a successful run means:

- The library loaded and unwrapped a real engine `VoxelManip` without
  crashing.
- The unofficial host peek of **one mapblock** at your position matched
  Lua `get_data` / `get_light_data` / `get_param2_data` (content id,
  light, param2).
- Extents match `get_emerged_area`, volume is 4096, and the area is
  mapblock-aligned.

### What It Does Not Promise

- Pathfinding, the map cache, or `push_blocks`. Those APIs are not
  involved.
- Empty VoxelManips, multi-block areas, unioned `read_from_map` holes,
  or mapgen VoxelManips. One loaded mapblock is all it copies.
- That the layout stays valid after an engine rebuild, a different
  compiler, or copying the library from another machine.
- A reasonable failure mode if offsets are wildly wrong. You can still crash
  the process. Don't forget about the nasal demons.

`host_layout=false` with an OK line only means the slow Lua `get_data`
path ran. It does **not** confirm the fast peek. If you expected
host-layout ingest, set `cpathfind.ENGINE_ROOT` in `minetest.conf` (see
[minetest.conf](#minetestconf)) and rebuild (see
[How `host_probe` works](#how-host_probe-works)).

### Success And failure

Success is a chat line like:

```
OK host_layout=true volume=4096 min=(x,y,z) max=(x,y,z) get_data match
```

Typical failures:

- `"cpathfind: not loaded"` — native library missing (build failed, or
  the mod is not in `secure.trusted_mods`).
- `"cpathfind: host m_data copy does not match get_data"` — host peek
  disagreed with Lua `get_data`. Wrong `ENGINE_ROOT`, compiler
  mismatch, or engine layout change. This is a Lua error, not a
  `false` return.
- Other copy errors (`VoxelManip has been deleted`, `m_data/m_flags is
  null`, not mapblock-aligned) also raise.
- Chat `false` messages: volume not 4096, packed content ids differ
  from `get_data`, min/max mismatch, or `host_layout` being `false` instead of
  `true`.

## Test Tools And Chat Commands

Operator-only helpers live under `tests/`, not `lua/`. They are not
the public client API ([API.md](API.md)). Using a tool or these chat
commands requires the `server` privilege.

### Test Tools

Each tool records a start on the first punch and a goal on the
second. A found path is drawn as particles for 60 seconds. Give the
items with `/giveme` (`give` privilege):

```
/giveme cpathfind:test_tool
/giveme cpathfind:astar
/giveme cpathfind:dijkstra
/giveme cpathfind:biastar
```

`cpathfind:test_tool` is the generic `cpathfind.find_path` tester.
There is no tool GUI, so this item is **intended to be
user-modified** for more advanced testing (algorithm, jump, flying,
body size, and the rest of the options in [API.md](API.md)). Edit
`tests/test_tool.lua` and restart the server. A few sample options are commented
in that file.

The other three call the matching `begin_*` package with native
defaults:

- `cpathfind:astar` — `A*`
- `cpathfind:dijkstra` — Dijkstra
- `cpathfind:biastar` — `Bidirectional A*`

### Chat Commands

- `/cpathfind_vmanip` — one-shot VoxelManip smoke test. See
  [Confirming a working build](#confirming-a-working-build).
- `/cpathfind_echo <text>` — echo a string through the native worker
  (PoC).
- `/cpathfind_coro <text>` — same idea on the stackful-coroutine echo
  job (PoC).

## Author

[BluebirdGreycoat](https://github.com/BluebirdGreycoat)

This mod is developed primarily for the Enyekala server (formerly *Must Test*),
and runs live there as the mob path-finding backend.

## License

MIT License. Code and documentation are covered by [LICENSE.txt](LICENSE.txt)
(`Copyright (C) 2026 Must Test Survival contributors`). This mod has no
in-game textures, models, or other media.
