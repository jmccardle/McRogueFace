# McRogueFace 0.6.0 — release notes

> Changes since the `0.5.0` tag.

0.6.0 is a first-run and safety release. A fresh clone now builds, boots and runs the engine's
default game without untracked files; the default game is a menu of tested recipes and demos
instead of Crypt of Sokoban; four memory-safety and access-control bugs in the importers and the
game API server are fixed; and the packages carry their licence notices, a pinned list of assets and
a Python with working `ssl`.

New features: It also brings the first 2D particle emitter, chunked and culled terrain and the
Entity3D polish pass.

Most of the issues closed this milestone trace back to a report from Niklas Klutz (@nik-kl), who
built McRogueFace from source on Apple silicon and sent thorough replication details.
https://github.com/nik-kl . Thank you for your review of the project

## Breaking changes and upgrade notes

| Change | What to do |
|---|---|
| **Crypt of Sokoban is no longer in the engine** (#703). It is its own project. The engine's default `scripts/game.py` is now the **cookbook launcher** (#720): a menu of 80 entries (67 recipes from `tests/snippets/`, 13 interactive demos). Enter opens an entry, Esc returns. | Replace `scripts/game.py` with your own game, or run yours directly: `mcrogueface path/to/game.py`. `mcrf_project init` and `dist` give a new game none of the launcher. |
| **`assets/` holds only what the engine ships** (#717): the font and its licence, `kenney_tinydungeon.png` and `tinydungeon.tsx`, `sfx/splat1.ogg`, and the sample models `crystal.glb` and `sprout.glb`. Packages used to carry whatever untracked files the builder had. | A game's own `assets/` is untouched. If your scripts loaded other files from the engine's `assets/`, ship them with your game. |
| **`VoxelGrid.load` / `from_bytes` raise `ValueError`** on a bad file (`OSError` if unreadable) instead of returning `False`, and leave the grid unchanged. Dimensions are limited to 1–16384 each and 2^28 voxels in total (#722). | Handle the exception; don't test the return value. |
| **Tiled: a tile layer must hold exactly `width*height` tile ids.** Base64, compressed and chunked (infinite) tile data, which used to load as empty layers, now raise. A DOCTYPE in a `.tmx` is refused (#723). | Export layers as CSV or JSON arrays, finite maps. |
| **LDtk: a malformed auto-rule is refused when the project loads**, and `resolve()` / `apply()` raise `ValueError` for one (#721). | Fix the rule in LDtk. The error names the file, rule set and rule uid. |
| **The game API server requires a token and checks `Host` and `Origin`** (#724). Every endpoint, `/health` included, needs `Authorization: Bearer <token>`; POSTs must be `application/json`; no wildcard CORS; it binds `127.0.0.1` only. `start_server()` raises on a bad port, token or origin, a port in use, or a server already running. The token is `server.token`. | Pass the token from your client, use `127.0.0.1` rather than `localhost` in URLs, and list browser origins with `start_server(allowed_origins=[...])`. |
| **`--exec` puts each script's directory first on `sys.path`** (#709), as `python script.py` does. `--exec x.py -i` runs `x.py` before the REPL instead of silently skipping it (#714). | Sibling imports from an `--exec` script now work. |
| **`Entity.move_speed` rejects negatives; `Entity3D.move_speed = 0` is an instant move** (#669). **A model-less `Entity3D` draws nothing** (its children still draw); `Model3D.cube()` asks for a cube (#655). A skinned model with no clip playing draws its rest pose (#656). | Give an entity the model you want drawn. |
| **Scene transitions:** an immediate `current_scene = c` or unregistering a scene ends a transition in progress, and unregistering the outgoing scene makes the transition's target current and runs its `on_enter`. | Check code that changes scenes during a fade. |
| **`mcrf_project run` / `dist` prefer the engine that is running them** over an installed one (#718). | Nothing, unless you relied on the old choice. A `mcrf.toml` engine-version requirement is not in this release. |

## Security

Four reports from https://github.com/nik-kl, all fixed on `master` in this release. Affected
versions are 0.5.0 and earlier.

| Advisory | Severity | Fix |
|---|---|---|
| GHSA-mwr3-cvg7-pgcm (#721) | high | An LDtk auto-rule whose `size` did not match its pattern overflowed a heap buffer in `resolve()` / `apply()`. Rules are validated at parse and again at use. |
| GHSA-jxv4-qwrp-8hq6 (#722) | medium | `VoxelGrid.load` / `from_bytes` multiplied the dimensions without checking for a wrap, so `get` / `set` reached outside the buffer. One size check guards every way of creating a grid. |
| GHSA-cm8r-gfpv-mgfp (#723) | medium | A Tiled layer with fewer tiles than `width*height` was read past its buffer in `apply_to_tile_layer`. The count must match exactly. |
| GHSA-3pp4-r3c8-pjvc (#724) | medium | The opt-in API server answered any web origin, so another site could read and drive a running game. See the table above for what it checks now. |

The import fuzzer now drives the code that consumes parsed files (LDtk `resolve` / `apply`, Tiled
`apply_to_tile_layer`, VoxelGrid use), with the reported files as seeds.

## New

- **`mcrfpy.ParticleEmitter`** (#107): a 2D particle emitter, a drawable usable in `scene.children`
  or a frame's children. Rate, lifetime range, velocity box, acceleration, colour and size over
  life, a particle cap, a seed, and `burst()` / `start()` / `stop()` / `clear()` / `particles()`.
  It runs on the simulation clock, so a seed reproduces the particles exactly under `step()`.
  Experimental, first slice: no emitters in `Viewport3D`, no GPU simulation, not tested on web.
- **Chunked, frustum-culled terrain** (#618): `MeshLayer` draws `build_terrain` geometry in chunks
  and skips the ones outside the view. `MeshLayer.chunk_size`, `.culling` and `.chunk_count`;
  `Viewport3D.terrain_stats`. Pixel-identical to the unchunked render, with a benchmark against
  0.5.0 (`tests/benchmarks/`).
- **Voxel layers upload only when the mesh changes** (#619): each `VoxelGrid` owns its vertex
  buffer; it used to be re-uploaded every frame.
- **Entity3D and `Model3D.from_mesh`** (#684): `from_mesh` takes buffer-protocol input
  (`bytes`, `array`, numpy) for vertices, faces and normals, accepts `__index__` and `__float__`
  scalars, and takes per-vertex `normals=`. Rest-pose and no-model rules above; the inverse bind
  matrices of a skinned model default to the bind pose (#614).
- **The default game is the cookbook launcher** (#720), on desktop and web. Every entry is launched
  and left again by the test suite and by every package's smoke test.

## Fixes

- A fresh clone boots: the default game no longer loads a gitignored texture (#706).
- `make deps` fails, naming the module and the package, when CPython is built without a required
  extension (`ssl`, `hashlib`, `ctypes`, `lzma`, `bz2`, `readline`, `curses`, `gdbm`, `sqlite3`,
  `uuid`, `zstd`, `zlib`); the `-dev` packages are documented, and the no-root `MCRF_SYSROOT`
  build supplies them (#707, #713).
- Linux aarch64 links: libghostty-vt no longer bundles Zig's UBSan runtime (which captured the
  engine's sanitizer reports and was the only source of `__extendxftf2`), and Zig 0.17.1 is
  provisioned on aarch64 as on x86_64 (#708, #716). Native arm64 has not been tested in CI.
- Demos that had rotted run again, and a smoke test runs every demo headless (#710).
- README: how to run your own game for a source build and for a release (#711). The unused 14 MB
  `forgejo-mcp` binary is out of the tree; history was not rewritten (#712).
- Web: `reset_python_environment()` returns non-zero and prints the traceback when `game.py`
  raises (#715).
- Scene transitions: see above. `TileMapFile`, `TileSetFile` and `LdtkProject` objects whose
  `__init__` never ran raise instead of crashing.

## Packages

- **One list of engine assets** (`cmake/engine_assets.txt`) drives the build, the web preload and
  packaging; a package whose `assets/` differs is refused, and every shipped asset needs a row in
  `THIRD_PARTY_LICENSES.md`.
- **Every package carries `LICENSE.md` and `THIRD_PARTY_LICENSES.md`** at its root (Windows also
  `PYTHON-LICENSE.txt`); a shipped library with no row fails the smoke test.
- **Every package boots its unmodified default game before any other check**, on Debian 13, Ubuntu
  24.04, Windows (under Wine) and the web build.
- **CPython 3.15.3** on all three platforms (3.15.0 before). Windows FreeType is 2.14.3 (was
  2.13.3); the web build keeps FreeType 2.13.3, the version Emscripten 5.0.0 pins.
- **Linux: `ssl` works on Ubuntu 24.04 and Debian 13.** CPython's `_ssl` and `_hashlib` are built
  against OpenSSL 3.0.13 headers, so the package needs only the host's `libssl3` (3.0 or newer)
  and bundles none.
- Known older components, not changed in this release: the Windows SFML audio DLLs (libvorbis
  1.3.4, libogg 1.3.2, libFLAC 1.3.1, OpenAL 1.18.1) and the web build's SQLite 3.39.0.
- The playground image's base is nginx 1.30 alpine-slim (Alpine 3.24), which drops curl, libxml2,
  libxslt and c-ares from it.
