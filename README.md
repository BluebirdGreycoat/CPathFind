# CPathFind

![A found path highlighted as red particles.](cpathfind.png)

CPathFind is a pathfinding library written in C++. The library is meant to hook
into a running Luanti (Minetest) server during the server's ordinary mod loading
process. Other mods running on the server can then call a function like
`cpathfind.find_path` and get a callback later with the result. The pathfinder
and other search algorithms run exclusively on isolated threads spawned inside
the compiled binary (`cpathfind.so` on Linux), so finding a long path does not
block the server's main thread the way `minetest.find_path` is required to.

The library can run `Dijkstra`, `A*`, or `Bidirectional A*` over a cached copy
of the map. Jump, drop, climb, flying, diagonals, and body size are just a
sampling of the options that can be passed to the request. A few other
highly-useful async search APIs are included as well. Public-facing mod API
details live in [API.md](API.md).

This is not intended to be a drop-in replacement for the engine pathfinder. The
Lua function parameters/returns and the algorithms are subtly different. The
mapblock caching mechanism the C++ binary uses, which makes this library
**non-blocking**, is also its weakness: when one of your callbacks is called,
you never get a report on the state of the map as it is at this instant: you
always get results that reflect the state of the map as it was a short while ago
(maybe some milliseconds, but the delay can be higher).

For some usecases, delayed results are OK (pathfinding being one major example
of such a usecase); for others, they are not, and you should keep using the
engine's core APIs.

To get a dedicated server running, start at [Quickstart](#quickstart).

## Who This Mod Is For

- Admin/developers with a serious nEEd for spEEd.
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
reasons, you also need Linux. :-)

## Who This Mod Is Not For

- Players. Nothing here is a player-facing item or node.
- People who want a ContentDB install. This mod requires a compiler, and I'm
  pretty sure the ContentDB doesn't ship one, heh.
- Distro or downloaded Luanti binaries **without** matching engine
  headers. If you cannot point this mod's build system at the source of *your*
  server binary, do not expect host-layout ingest to be safe.
- Windows or other hosts that do not load Linux shared libraries. This mod's
  build system currently doesn't have a Windows build path.
- Operators who cannot use `secure.trusted_mods`. Without an insecure
  environment the native library never loads.

## Quickstart

Here are the minimum steps to get up-and-running fast after you download or
git-clone this mod. They assume a Linux host and a Luanti binary you compiled
yourself. Later sections in this README cover the dirty details.

**1. Install build packages.** You need a C++23 compiler (`g++`), GNU Make,
bash, `pkg-config`, LuaJIT headers, and Boost.Context. On Debian/Ubuntu:

```bash
sudo apt install g++ make pkg-config libluajit-5.1-dev libboost-context-dev
```

Since you already compile Luanti, you most likely have these deps. Boost is the
one you might not have.

**2. Make a note of the engine source tree** that produced the running `luanti` /
`luantiserver` binary on this host. Autobuild compiles against those
headers, and you need the path.

**3. Put the mod in the server's `mods/` folder.** The directory must contain
`mod.conf` and `init.lua` (like so: `mods/cpathfind/mod.conf`).

**4. Edit your `minetest.conf`.** Add `cpathfind` to `secure.trusted_mods`
and point autobuild at the engine source:

```
secure.trusted_mods = cpathfind
cpathfind.ENGINE_ROOT = /path/to/your/luanti/source
```

The engine path has to be the path to the directory that contains the engine's
`CMakeLists.txt` and its `README.md`: it must have subdirs `src/` and `lib/`. If
you can't find `src/` at the path, it's the wrong path!

You can also tell the mod's autobuild where to find Boost:
`cpathfind.BOOST_INCLUDE` and `cpathfind.BOOST_LIBDIR` are needed when the host
does not match the Makefile defaults (`/usr/include` and
`/usr/lib/x86_64-linux-gnu`). See [minetest.conf](#minetestconf).

**5. Start the server.** On first process load, if the mod is
trusted, autobuild compiles into the world tree and loads
`$worldpath/bin/cpathfind.so`. You do not need to run `build.sh`
yourself. Success looks like this in the server log:

```
[cpathfind] native library loaded.
```

**6. Confirm in-game** with the `server` privilege:

```
/cpathfind_vmanip
```

A good result is `OK host_layout=true` and `get_data match`. If you see
`host_layout=false`, then the most likely problem is that
`cpathfind.ENGINE_ROOT` did not point at the headers for this server; fix the
path and restart the server.
See [Confirming a working build](#confirming-a-working-build).

A failed autobuild leaves the module unloaded, and mod-facing Lua APIs will
usually return `"cpathfind: not loaded"`. Check `secure.trusted_mods`, and also
`cpathfind.ENGINE_ROOT`. Look for the line `[cpathfind] native build failed` in
debug.txt.

## Build Environment

This mod is developed on **Linux x86_64**: `g++` with `-std=c++23`, GNU Make,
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

GNU Make reads these from your shell environment. CLI / development builds use
the environment you execute `build.sh` from. Autobuild inherits the environment
the server runs in: when the server executes `build.sh` (from the mod's root
directory, next to `init.lua`) it applies `cpathfind.ENGINE_ROOT`,
`cpathfind.BOOST_INCLUDE`, and `cpathfind.BOOST_LIBDIR` from host
`minetest.conf` if set (see [minetest.conf](#minetestconf)). Those three
override the same-named environment variables. More advanced knobs cannot be set
from the `minetest.conf`, and will be read from the environment.

- **`ENGINE_ROOT`** — Path to the Luanti source tree that produced the running
  binary. This mod's `host_probe` compiles against `src/voxel.h` and
  `src/script/lua_api/l_vmanip.h` under this path. Default:
  `/mnt/files/public/luanti`. You will certainly need to override this. When
  using autobuild: set `cpathfind.ENGINE_ROOT` in `minetest.conf`.
- **`BOOST_INCLUDE`** — Path to Boost headers. Default: `/usr/include`.
  The build script `build.sh` exports this default if the variable is unset. If
  using autobuild: set `cpathfind.BOOST_INCLUDE` in `minetest.conf`.
- **`BOOST_LIBDIR`** — directory containing `libboost_context`. Default:
  `/usr/lib/x86_64-linux-gnu`. Script `build.sh` exports this default if unset.
  Autobuild: `cpathfind.BOOST_LIBDIR` in `minetest.conf`.
- **`BOOST_CONTEXT_LIB`** — linker `-l` name. You may need to set this if your
  system's Boost doesn't name their libraries the standard way.
- **`CXX`** — C++ compiler.
- **`CXXFLAGS`** — compiler flags.
- **`CPPFLAGS`** — even more compiler flags.
- **`CPATHFIND_BINDIR`** — where the library (`cpathfind.so`) is written.
  Default (when you run `build.sh` with no args): `cpathfind/bin`. Autobuild
  (`build.sh "$worldpath"`) sets this to `$worldpath/bin`.
- **`CPATHFIND_BUILDDIR`** — object files and the `host_probe` binary.
  Default (no-arg run of `build.sh`): `src/` for the library, `src/deps/` for
  the probe. Autobuild sets this to `$worldpath/build`.
- **`CPATHFIND_INCLUDEDIR`** — generated `vmanip_layout.hpp` (produced by the
  `host_probe`). Default (`build.sh` with no arg): `src/deps`. Autobuild sets
  this to `$worldpath/include`.

## minetest.conf

When the Luanti server runs and builds the library (called autobuild) it passes
these `minetest.conf` keys to the `build.sh` script.

```
cpathfind.ENGINE_ROOT = /path/to/your/luanti/source
cpathfind.BOOST_INCLUDE = /usr/include
cpathfind.BOOST_LIBDIR = /usr/lib/x86_64-linux-gnu
```

The mod passes them as `NAME=VALUE` arguments to `build.sh`, which
exports them and **overrides** the process environment so GNU Make can use them.
If you don't set these names in `minetest.conf` or export them as environment
variables yourself, then `build.sh` and the Makefiles keep their defaults
(see [Environment Variables](#environment-variables)).

`BOOST_INCLUDE` and `BOOST_LIBDIR` are optional if the Makefile
defaults match the host. `ENGINE_ROOT` almost always needs a real
path.

Other knobs (`CXX`, `CXXFLAGS`, `BOOST_CONTEXT_LIB`, `CPATHFIND_*`)
can't be set in `minetest.conf` and must come from the process environment.
CLI / development builds (when you call `build.sh` directly) do not read
`minetest.conf` at all.

The library's worker thread pool size is `cpathfind.THREAD_COUNT`
(default **2** if not set). Changing it takes effect on the next restart.

```
cpathfind.THREAD_COUNT = 2
```

Unused map-cache blocks older than `cpathfind.MAPCACHE_TIMEOUT` seconds
are dropped (default **1800**, 30 minutes). Values below 60 are raised to
60. Changing it takes effect on the next restart.

```
cpathfind.MAPCACHE_TIMEOUT = 1800
```

Native health metrics (mapblock ingest, MapManager cache occupancy, and
completed map-job stats) go to `cpathfind.log` beside `cpathfind.so`.
Override the path with `cpathfind.LOG_OUTPUT`. Empty or unset keeps the
default. Changing it takes effect on the next restart. Each flush line
totals event counters, keeps the latest cache occupancy gauges, and
adds per-second and per-job rates where they make sense.

```
cpathfind.LOG_OUTPUT = /var/log/cpathfind.log
```

## Building

The build script `build.sh` always builds `host_probe` (`make -C src/deps`) and
then the library (`make -C src`). Where those artifacts land depends on whether
the server invoked the script or you did.

If the server runs the script, that's called autobuild. When you run the script
yourself without arguments, that's a CLI / development build.

For autobuild, set `cpathfind.ENGINE_ROOT` (and the Boost paths if
needed) in host `minetest.conf` (see [minetest.conf](#minetestconf)).
CLI builds still require you to prefix env vars (see
[Environment Variables](#environment-variables)).

### Server Autobuild

On first load of the process, if `cpathfind` is in `secure.trusted_mods`, the
mod runs:

```bash
bash cpathfind/build.sh "$worldpath" [ENGINE_ROOT=...] [BOOST_INCLUDE=...] [BOOST_LIBDIR=...]
```

The worldpath argument switches output to the **world** tree. This is needed
because the game mods directory may be read-only. Your world directory will get
subdirs as shown here:

- `$worldpath/bin/cpathfind.so` — the mod's compiled library.
- `$worldpath/include/vmanip_layout.hpp` — generated probe header.
- `$worldpath/build/` — object files and the `host_probe` program.

The autobuild is silent when Make considers the library current; you only
see compiler lines in debug.txt when something actually rebuilds. A failed build
leaves the native module unloaded, OR you could end up loading a previous
version of the module (if you don't clean dirs), which can be a development
shotgun.

If you change C++ sources, restart the server. Autobuild runs again on that next
start and loads the new library from the world-path.

#### Why Autobuild

I chose this build system for **quick iteration**, so I wouldn't have to
deal with an install pipeline while developing this library. I just edit C++
under `src/`, restart Minetest, and I can test right away. Autobuild compiles
those sources into the world tree and loads the new library. This adds to
the server's startup time if the library is not built yet; if make considers
that the library is already built, the increase to startup time is negligible.

### Development Build

A CLI run of `build.sh` with **no** world argument stays next to the sources.
Prefix it with `ENGINE_ROOT` (and any other overrides from
[Environment Variables](#environment-variables)) like so, assuming your working
directory is at the mod root:

```bash
ENGINE_ROOT=/path/to/your/luanti/source bash ./build.sh
```

That writes the library at `./bin/cpathfind.so`, objects
under `src/`, and `src/deps/vmanip_layout.hpp` plus `src/deps/host_probe`.
Use this to compile without starting Luanti. This is useful if you want to read
the compiler messages directly without having to dig them out of debug.txt.

If you compile without using the `build.sh` script, remember not to skip the
probe step. `make -C cpathfind/src` alone does not generate
`vmanip_layout.hpp`. To force the probe against a new engine tree:

```bash
ENGINE_ROOT=/path/to/your/luanti/source make -C ./src/deps clean all
bash ./build.sh
```

A development library is **not** what a running server loads. In-game
load looks for `$worldpath/bin/cpathfind.so` from autobuild. After an in-tree
source change, restart the server so autobuild compiles into the world's `bin/`
and remaps the library.

### How To Get A Clean Build

Have you ever known the frustration of making a change to some source code,
restarting your program, and somehow the change doesn't affect anything? You may
have been shot by the most annoying footgun of all: accidentally loading
previous versions of something.

Fixing this means you need to manually delete all build artifacts inside `bin/`,
`build/` and `include/` from the world-directory. The makefile's clean command
only cleans files from the mod's source tree, NOT the world directory.

## How `host_probe` Works

The `host_probe` helper program is what this mod uses to figure out how to get
inside a running Luanti server, so it can copy chunks of the map directly, as
fast as the metal can handle.

Luanti has no C API that hands a loadable module the VoxelManip node
array. Lua `VoxelManip:get_data()` builds a table of one integer per
node. That is fine for small tools and too slow for bulk chunk copying.

The `host_probe` is a **separate small program** (`src/deps/host_probe.cpp`).
It is **not** linked into the main mod library. Its sole purpose is to generate
a layout header: `vmanip_layout.hpp`.

1. `build.sh` runs `make -C src/deps` first, which builds `host_probe`.
2. If the tree in `ENGINE_ROOT` has `src/voxel.h`,
   `src/script/lua_api/l_vmanip.h`, and `src/map.h` (see
   [minetest.conf](#minetestconf) and
   [Environment Variables](#environment-variables)), the probe is compiled
   **against those headers**. You must use the same compiler chain you
   used to build the server. (Additionally, `cpathfind` expects C++23.)
3. It measures `sizeof` / `offsetof` (VoxelManip userdata →
   `LuaVoxelManip*` → `MMVManip*` / `VoxelManipulator` → `m_data`, plus
   MapNode and VoxelArea fields). It does **not** construct engine
   objects or call their methods, which means we're relying on a GCC extension.

   Some safety-net `static_assert` lines will stop the `host_probe`
   compile if `MMVManip` no longer shares `VoxelManipulator` member offsets, if
   `vm` / `m_data` / `m_flags` are no longer raw pointers, or if
   `MapNode` / `v3s16` layout no longer matches what's expected.
4. It writes `vmanip_layout.hpp`. The library includes that generated
   header only — not Luanti’s own headers — and low-level `memcpy`s the node
   array when it gets a VoxelManipulator at runtime.
5. If those engine headers are missing, the Makefile writes a stub with
   `CPATHFIND_HAVE_HOST_LAYOUT 0`. Note: the main mod library will still
   compile! The library's block copying then falls back to Lua `vm:get_data`,
   which is a workaround, but probably slower).

That is why a self-compiled engine matters: the probe has to see the
**same struct layout** the running server was built with.

### Caveats

- This is an **unofficial C++ layout ABI**. Luanti does not promise
  VoxelManip offsets to mods. A real engine C export of `m_data` would
  replace this workaround. (Hint, hint!)
- **The built library is ABI-compatible only with the server it compiled
  against.** A binary built against engine commit A is not safe on engine commit
  B, or on a binary built with a different compiler, libstdc++, or ABI.
- Wrong offsets do not fail politely. You can crash the process or
  ingest garbage map, or worse, produce nasal demons. After an engine checkout,
  run the probe again, rebuild the library, and restart Luanti. Then confirm
  in-game with `/cpathfind_vmanip` (see
  [Confirming a working build](#confirming-a-working-build)).
- `offsetof` on the engine structs is a GCC/Clang extension. The probe is not
  a portable C++ standard-layout dump. The `static_assert` lines catch a
  virtual base or extra leading base on `MMVManip`, and member-type
  changes the peek would misread. They do not catch a Lua userdata ABI
  change or a compiler mismatch with the running server.
- The engine source tree is not automatically discovered from the mod; you must
  set `cpathfind.ENGINE_ROOT` in `minetest.conf` or `ENGINE_ROOT` in the
  process environment (see [minetest.conf](#minetestconf) and
  [Environment Variables](#environment-variables)). If autobuild can't produce
  a working `host_probe`, you silently get the Lua fallback rather than the
  fast-path.
- Any change to the C++ source code needs a full process restart. This would
  seem obvious, but some of us are doing some black magic pointer-chasing over
  here and tend to forget mundane details.
- Do not copy the library (`cpathfind.so`) from another machine or
  another Luanti build and expect host-layout to be valid.

## Confirming A Working Build

`/cpathfind_vmanip` is a **smoke test** of the VoxelManip snapshot copy against
the running server. It is a test command for **server operators** who have
compiled this library against the system's Luanti headers.

Run it after the native library loads, standing in the world, with the `server`
privilege. Run it again after you rebuild the engine or the library, to make
sure nothing broke.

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
  involved, this is just a low-level test.
- Empty VoxelManips, multi-block areas, unioned `read_from_map` holes,
  or mapgen VoxelManips. One loaded mapblock is all it copies.
- That the layout stays valid after an engine rebuild, a different
  compiler, or copying the library from another machine.
- A reasonable failure mode if offsets are wrong. You can still crash
  the process, or release nasal demons into your house.

`host_layout=false` with an OK line means the slow Lua `vm:get_data`
path ran. The fast-path was not taken. This most likely means you did
not set `cpathfind.ENGINE_ROOT` in `minetest.conf` (see
[minetest.conf](#minetestconf)).

### Success And failure

Success is a chat line like:

```
OK host_layout=true volume=4096 min=(x,y,z) max=(x,y,z) get_data match
```

Typical failures:

- `"cpathfind: not loaded"` — native library missing (build failed, or
  the mod is not in `secure.trusted_mods`).
- `"cpathfind: host m_data copy does not match get_data"` — host peek
  disagreed with Lua `vm:get_data`. Wrong `ENGINE_ROOT`, compiler
  mismatch, or engine layout change.
- Other copy errors (`VoxelManip has been deleted`, `m_data/m_flags is
  null`, not mapblock-aligned) also raise.
- Chat messages: volume not 4096, packed content ids differ
  from `vm:get_data`, min/max mismatch, or `host_layout` being `false` instead
  of `true`.

## Test Tools And Chat Commands

Test helpers live under `tests/`, not `lua/`. They are not
the public client API ([API.md](API.md)). Using a tool or these chat
commands requires the `server` privilege.

### Test Tools

Each tool records a path-start on the first punch and a path-goal on the
second. A found path is drawn as particles for 60 seconds. Obtain the
tools with `/giveme`:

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

The other three test specific algorithms with fixed parameters:

- `cpathfind:astar` — `A*`
- `cpathfind:dijkstra` — `Dijkstra`
- `cpathfind:biastar` — `Bidirectional A*`

### Chat Commands

- `/cpathfind_vmanip` — one-shot VoxelManip smoke test. See
  [Confirming a working build](#confirming-a-working-build).
- `/cpathfind_echo <text>` — echo a string through the native worker
  (PoC). This tests that the library's multithread workers are working.
  Your text should be echoed back to you 4 times, a few seconds between each.
- `/cpathfind_coro <text>` — same idea on the stackful-coroutine echo
  job (PoC). Unlike the other command, this one does not have a "fake work"
  delay. You should get 4 text echoes instantly.

## Author

[BluebirdGreycoat](https://github.com/BluebirdGreycoat)

This mod is developed primarily for the Enyekala server (formerly *Must Test*),
and runs live there as the mob path-finding backend.

## License

MIT License. Code and documentation are covered by [LICENSE.txt](LICENSE.txt)
(`Copyright (C) 2026 Must Test Survival contributors`). This mod has no
in-game textures, models, or other media.
