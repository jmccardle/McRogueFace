# McRogueFace 0.7.1 — release notes

> Changes since the `0.7.0` tag. There are no API changes. Coming from 0.6.0? Read the
> [0.7.0 notes](release-notes-0.7.0.md) as well.

## Fixes

- **Games packaged for the web run an optimised engine** (#861). `mcrf_project dist --platform web`
  configured its build with no build type, so every game shipped an engine compiled without
  optimisation. It asks for a Release build now. Measured with two 3D games: a frame costs between a
  third and two thirds less, and `mcrogueface.wasm` goes from 21.6 to 15.6 MB. **Package your web game
  again to get this**; an existing `build-web/` is reconfigured. The engine's own web package and the
  playground were always Release builds.
- **The playground shows the engine's version** (#863). The page asked for it before Python had
  started, and the header read `vError: Python not initialized`.

## Known issues

- On the web, saving by writing a new file and renaming it over the old one logs a failed sync
  (#862). Write the save file in place, or call `mcrfpy._sync_storage()` after the rename.
