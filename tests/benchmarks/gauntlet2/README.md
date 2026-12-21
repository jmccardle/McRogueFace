# Gauntlet 2

Gauntlet 2 replaces the Gauntlet (`tests/benchmarks/gauntlet/`, issue #781). The idea is the
same: scenes get harder until the frame budget breaks. What changes is how they are measured.

- Every workload is fixed: the seed, the counts and the window size (1280x720) are all set.
  Vsync and the frame limit are turned off and read back.
- Every frame time is recorded. Each window reports the mean, the median, the modal bin,
  P90/P95/P99/P99.9, the max, the frames over 16.7 ms and over 33.3 ms, the 1% low FPS, the tail
  share, and spikes tagged with the garbage collections they line up with.
- A capacity search replaces the doubling staircase. It doubles the count to bracket N*, then
  binary-searches to within 2% for the largest count whose **P95 frame time fits 16.7 ms**. A
  candidate N* must pass 2 of 3 confirm windows.
- The headline number is the **Capacity Score**, the geometric mean of N* over the capacity
  scenes, in objects. The Throughput Score (1000 / geomean P50) and the Smoothness Score
  (1000 / geomean P99) are printed beside it.

Every number is **submit + present** time: the wall time between frames. The engine has no
GPU finish or timer queries yet, so GPU work counts only as far as the driver blocks on it at
present.

## Files

| File | Runs in | What |
|---|---|---|
| `suite.toml` | both | The frozen suite: scenes, tiers, windows, search settings, `version`. |
| `runner.py` | host python3 | CLI with `run`, `compare`, `report` and `calibrate`. Starts one engine process per job. |
| `hostenv.py` | host | Private Xvfb, quiet-machine gate, temperatures, `glxinfo` renderer check, memory cgroup. |
| `report.py` | host | Markdown for a run, and A/B comparison with bootstrap CIs. |
| `bridge.py` | host | Runs the old Gauntlet and Gauntlet 2 interleaved on several builds. |
| `engine_main.py` | engine | Entry point for one job: sets up the window, the frame hook and the harness. |
| `harness.py` | engine | Frame recorder, measuring windows, the tier and search job runners. |
| `alloc.py` | engine | Family A, allocation timed per operation. |
| `scenes/` | engine | The scenes: `trials.py` (S1-S6), `churn.py` (C), `batch.py` (B), `synthetic.py` (X1). |
| `stats.py`, `search.py` | both | Pure Python statistics and the capacity search. |
| `safety.py` | engine | RSS reading (copied from the old Gauntlet). |
| `bridge_old_trial.py` | engine | Runs one trial of the old Gauntlet's own code and writes its result. |

The scenes use only mcrfpy API that already existed at tag 0.6.0, so the same suite runs on
every build being compared. The engine side runs on the engine's CPython (3.15); the host
side needs Python 3.11+ (for `tomllib`), `Xvfb`, `glxinfo`, and `systemd-run --user` for the
memory cgroup.

## Running

```bash
make gauntlet2 G2_ARGS="--smoke"                          # all scenes, tiny, ~15 s
make gauntlet2 G2_ARGS="--search --allow-unfrozen"        # tiers + capacity searches
make gauntlet2 G2_BIN=/path/to/other/build/mcrogueface    # any build

python3 tests/benchmarks/gauntlet2/runner.py run --bin build/mcrogueface --out OUT \
    [--smoke] [--scenes S1,S2] [--search | --search-only [--search-all]] [--profile llvmpipe|gpu] \
    [--display :N] [--gc-frozen] [--reference REF/run.json] [--max-temp 60]
python3 tests/benchmarks/gauntlet2/runner.py compare --a A1/run.json A2/run.json --b B1/run.json B2/run.json [--aa AA/run.json] --out cmp.md
python3 tests/benchmarks/gauntlet2/runner.py report OUT/run.json
python3 tests/benchmarks/gauntlet2/runner.py calibrate --bin build/mcrogueface --out CAL
```

`run` writes `OUT/run.json` (the result file of spec section 11.1, with the raw per-frame
arrays: int32 microseconds, zlib, base64) and `OUT/report.md`. Each job's job file, log and
result are kept under `OUT/jobs/`.

- **Display.** By default each engine process gets its own Xvfb server (`-noreset`,
  1920x1080), so the renderer is Mesa llvmpipe and the profile is `llvmpipe`. `--display`
  uses an existing display instead (profile `gpu` on a real one). The runner refuses `:0`.
- **Renderer check.** The engine exposes no GL renderer string to Python, so the check is
  made from outside the engine, on the same display: `glxinfo -B` must report llvmpipe for the
  `llvmpipe` profile, and must not for `gpu`. The engine process also lists the GL driver
  libraries it mapped (`/proc/self/maps`). For `llvmpipe`, Mesa's software driver
  (`libgallium`) must be among them. A failed check fails the job.
- **Quiet machine.** Scored runs wait before each job until the 1-minute load average is below
  1.0 (`--max-load`), and the package temperature below `--max-temp` if one is given. The wait
  gives up after `--gate-wait` seconds and fails. Load and temperature are recorded before and
  after every job. `--smoke` skips the gate.
- **Frozen suite.** A scored `run` with tiers refuses an unfrozen `suite.toml`, unless
  `--allow-unfrozen` is given (the results are then stamped `frozen=false`). `compare` refuses
  runs whose suite hash or profile differ.

## Frame timing: which hook, and how it was proved

The benchmark scene is a Python subclass of `mcrfpy.Scene` with an `update(dt)` method.
`GameEngine::doFrame()` calls `McRFPy_API::updatePythonScenes(frameTime)` once per frame, for
the current scene, and only a Python subclass's `update()` is called (#343). This is true at
tag 0.6.0 and on master. `update()` timestamps itself with `perf_counter_ns()`. The gap
between two consecutive calls is exactly one frame period: the rest of that frame's
simulation, its render and present, and the next frame's timers.

**Timers are not used for timing.** A Timer catches up after a late frame (#397) and then
fires several times in one frame. The old Gauntlet's 16 ms sampler had to drop duplicates
by `current_frame`, and it saw at most one frame in every 16 ms.

**The proof runs in every window.** The number of `update()` calls in a window must equal
the change in `get_metrics()["current_frame"]` over that window. `current_frame` is
incremented once per `doFrame`, after present. If the two differ, the job fails with a
`HookError`. As a second check, the median of the engine's own `dt` (its frame clock) is
recorded next to the median of the hook's deltas (`hook_check.engine_vs_hook_p50`). In the bridge
smoke (all five builds, SFML and SDL3, 2026-12-21) the counts matched in every window, and the
ratio was 0.97-1.06 over 30-frame windows.

**Attribution.** `frames[i]` is the period that starts at `update()` call `i`. So the work a
scene does in `on_frame(i)`, a garbage collection that starts during period `i`, and the
timers that open frame `i+1` are all counted in `frames[i]`.

**Vsync.** The engine sets `mcrfpy.window.vsync = False` and `framerate_limit = 0`, as the old
Gauntlet's `disable_vsync()` did. It also sets `resolution` and `game_resolution` to 1280x720.
Then it reads all four back. Any mismatch fails the job; the old helper swallowed the error.
On master the vsync getter reports the platform window's real state (#757). On 0.6.0 it
reports the stored value.

## Statistics (`stats.py`)

- Percentiles use linear interpolation between the closest ranks (Hyndman-Fan type 7, numpy's
  default).
- The modal bin is the fullest 0.25 ms bin; ties go to the lower bin, and the bin's centre is
  reported.
- 1% low FPS is 1000 / the mean of the slowest ceil(n/100) frames.
- Tail share is the fraction of the window's time spent in frames longer than 2x the median.
- Spikes are frames longer than 3x the median, recorded as `[index, ms, gcN]`.
- For B scenes, event frames (the burst frame and the next `event_k` = 2) are reported apart
  from the quiet frames.
- The bootstrap resamples A and B independently, with replacement, at their own sizes (2000
  replicates), and gives a percentile 95% CI on the % change of P50, P95 or P99. A result is
  "no change" when the CI holds 0, or when |delta| is inside the A/A noise floor. The floor is
  the spread of the A legs, or the `--aa` run.

Tests: `tests/unit/gauntlet2_stats_test.py` checks hand-computed percentiles, the modal bin,
1% low, tail share, spikes, the event split and the bootstrap. The bootstrap is checked on a
degenerate case (the CI is exactly the shift) and against the normal approximation (within
15%). `tests/unit/gauntlet2_search_test.py` runs the search against fake measurers with a
known N*. Both are pure Python and finish in under a second, in the suite or with `python3`.

## Scenes

The seed of each scene is derived from its id and the suite version (spec D5). Only committed
engine assets are used.

| Id | Family | Workload | Tier / capacity variable |
|---|---|---|---|
| S1 | S | **ui_avalanche**: depth-5 Frame trees (a Caption and a Sprite per level, 15 elements per tree); the top-level z-order is shuffled every 100 ms | elements |
| S2 | S | **entity_swarm**: SEEK entities on a 40x25 grid; `grid.step()` every 100 ms; the target moves and the Dijkstra map is rebuilt every 4th step | entities |
| S3 | S | **grid_titan**: a SxS grid with a TileLayer and a ColorLayer, zoomed to fit 620 px; every 100 ms the camera orbits and a rolling 32x32 ColorLayer region is rewritten | grid side S |
| S4 | S | **pathfinder_rush**: a 60x40 pillar maze; Q `find_path` queries every 100 ms | queries per tick |
| S5 | S | **sightline_siege**: a 50x32 grid with 16% walls; entities random-walk and call `update_visibility()` every 100 ms | FOV entities |
| S6 | S | **animation_storm**: 16 px Frames, each with two self-relaunching animations (x with a random easing, `fill_color.r`) | animations (2 per frame) |
| C1 | C | UI churn: a population P of Frame/Caption/Sprite (1:1:1); every frame the oldest k are destroyed and k created | k as a fraction of P |
| C2 | C | entity churn: the same on a 256x256 grid drawn whole | k fraction; capacity variable P at k = 5% |
| C3 | C | particles: `rate` Sprites spawned per frame, each living 30 frames | spawn rate |
| B1 | B | UI batch: every 60 frames, b of P destroyed and created | b fraction |
| B2 | B | entity batch: the same with entities | b fraction |
| B3 | B | level swap: every 120 frames a new 256x256 grid (filled TileLayer and ColorLayer, N entities) is swapped in and the old one dropped | entities per level |
| A1 | A | Grid create at 64^2-4096^2 cells, and create with two filled layers (the Crucible's `grid_alloc`) | ms per create, per Mcell; destroy time |
| A2 | A | grid grow: there is no resize API at 0.6.0 (recorded as n/a), so it is measured as create-and-swap | op ms, first-render ms |
| A3 | A | attach a filled TileLayer and ColorLayer, first frame minus second frame | first-render ms |
| A4 | A | create and destroy 1k/10k/100k Frame, Caption, Sprite, Entity | us per object (A5, teardown, is the destroy half) |
| A6-A8 | A | the Crucible's `grid_fill`, `layer_fill`, `entity_churn` | per cell / per op |
| X1 | X | synthetic: busy-waits n x 10 us per frame; validates the search, not scored | spin units |

S1-S6 copy the old trials workload for workload (spec D14), with these differences:
- There is no HUD. The old one drew a 60-bar sparkline and captions at 10 Hz, a constant cost.
- The window is 1280x720 instead of 1024x768. GRID TITAN's arena moves up 55 px to stay on
  screen, and ANIMATION STORM's arena is 20 px shorter. S1's tree rows still run off the
  bottom, as they did before.
- Seeds follow D5 rather than the old constants.
- Their work stays on the 100 ms simulation tick, an `mcrfpy.Timer` (the old cadence). The
  spec's "M queries per frame" for S4/S5 is not used: the S scenes have to be the old trials
  for the Gauntlet view to mean anything.

### Capacity and the Gauntlet view

The capacity scenes (D7) are S1, S2, S3, C2 at k = 5%, and S6. The Capacity Score is their
geometric mean. S4 and S5 are searched as well, but only for the Gauntlet view: every old
trial gets a level. They are not part of the score. The score mixes units (elements,
entities, grid side, animations), so read it as a ratio between runs, not as a count of
objects.

A probe works like this:
1. `set_count(n)` grows or shrinks the live objects incrementally. The time this takes is
   recorded but is outside the window.
2. 60 settle frames, then a 60-frame warm-up and a 600-frame window (D6), capped at 30 s.
3. The probe passes if the window's P95 is at most 16.667 ms, no 3 frames went over 100 ms
   (the old Gauntlet's hard cap), and the window was not cut short by its time cap.

Each result has a `bound`:
- `budget`: the normal case.
- `cap`: `max_n` passed, so N* is a lower bound.
- `memory`: an RSS refusal shaped the bracket.
- `floor`: even n = 1 failed.

GRID TITAN's `max_n` is reduced to the largest side whose predicted footprint fits
`mem_budget_mb`. The prediction is the old trial's own model: grid data plus two layers of
chunk textures.

The Gauntlet view gives the old level as the largest k with `round(base x growth^k) <= N*`,
using each old trial's own base and growth. On the same build and machine it should land on
the old Gauntlet's `max_load`, and the bridge checks this. The old ramp sampled P95 from a 16 ms
timer (about one frame in four at 250 FPS), where Gauntlet 2 records every frame. Off-by-one
levels are therefore possible where the tick burst sits near the P95 boundary.

## Safety

A capacity search must not take the machine down. There are four layers:
- **Memory cgroup.** Every engine process runs in a `systemd-run --user --scope` with
  `MemoryMax=--mem` (default `$GAUNTLET_MEM`, 4G) and no swap. This is the old
  `make gauntlet` backstop (#469). Running without it needs `--no-cgroup`.
- **RSS ceiling.** After every `set_count`, a probe above `--rss-mb` (default 3000) is refused
  and counted as a fail. A fixed tier above the ceiling fails the job.
- **Predicted footprint.** `predict_bytes()` lowers `max_n` before anything is allocated, and
  family A skips sizes predicted over the budget, saying so.
- **Time limits.** The 3-strike 100 ms hard cap and the window time caps end a hopeless probe
  early. Every job also has a timeout.

## Calibration (spec D4), not yet run

`runner.py calibrate --bin <reference build> --out CAL` runs, for each S/C/B scene, a capacity
search on the **median** (P50 at 16.7 ms, about 60 FPS). It then writes
`CAL/calibration.toml` with proposed tiers:
- `[N/4, N, 4N]` for scenes whose tier is a count;
- the population P = N for C1/C2/B1/B2, whose tiers are fractions.

It never edits `suite.toml`. Review the proposal, copy it in, set `frozen = true` and
`version = 1`. Run it on the reference machine, quiet, with the `llvmpipe` profile, on the
reference build (D10).

Estimated duration: 12 scenes x about 14 probes x 720 frames. Near the boundary that is about
12 s a probe, faster below it, so about **30-45 minutes**.

## Bridge (old Gauntlet vs Gauntlet 2)

```bash
W=.claude/worktrees
python3 tests/benchmarks/gauntlet2/bridge.py \
  --build v060-sfml=$W/bench-060/build/mcrogueface --build rb-sfml=$W/bench-2dc2/build/mcrogueface \
  --build b9-sfml=$W/bench-b9/build-sfml/mcrogueface --build b9-sdl3=$W/bench-b9/build/mcrogueface \
  --build master-sdl3=$W/bench-master/build/mcrogueface --rounds 3 --out <DIR> [--dry-run] [--smoke]
```

See the `bridge.py` docstring for the schedule. Legs are interleaved per trial or scene
across builds, for R rounds, so the A/A floor comes from the repeated legs of the same build.
The old legs run the old Gauntlet's own code from a copy made under `<DIR>/old_tree`, so
`tests/benchmarks/baseline/gauntlet/` is never touched. Each Gauntlet 2 record
`<DIR>/runs/<build>.rN.json` is a valid `runner.py compare` input.

`--dry-run` prints the schedule and a wall-time estimate from a rough model: an old leg is
about 30 s, a search about 120 s, a tiers leg about 90 s and an A leg about 40 s. Quiet-gate
waits come on top. For the five bridge builds:

| rounds | all scenes | `--no-rest` (six trials only) |
|---|---|---|
| 2 | 320 legs, ~6.6 h | 180 legs, ~4.0 h |
| 3 | 480 legs, ~9.9 h | 270 legs, ~6.0 h |

A `--smoke` bridge (1 round, 5 builds, 160 legs) took 2.2 minutes.

Calibrate and freeze `suite.toml` before the scored bridge, so its tier numbers are the ones
used from then on. The capacity searches and the Gauntlet view do not depend on the tiers.
