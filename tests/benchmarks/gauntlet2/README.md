# Gauntlet 2

Gauntlet 2 replaces the Gauntlet (`tests/benchmarks/gauntlet/`, issue #781). The idea is the
same: scenes get harder until the frame budget breaks. What changes is how they are measured.

- Every workload is fixed: the seed, the counts and the window size (1280x720) are all set.
  Vsync and the frame limit are turned off and read back.
- Every frame time is recorded. Each window reports the mean, the median, the modal bin,
  P90/P95/P99/P99.9, the max, the frames over 16.7 ms and over 33.3 ms, the 1% low FPS, the tail
  share, and spikes tagged with the garbage collections they line up with.
- A capacity search replaces the doubling staircase. It brackets N*, then binary-searches for
  the largest count whose **P95 frame time fits 16.7 ms**, to a resolution of 10 steps per old
  Gauntlet level (`--resolution`; growth 1.6 gives 4.8% steps). A candidate N* must pass 2 of
  3 confirm windows, and one step above it is tried the same way (if it holds, N* moves up).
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
    [--display :N] [--gc-frozen] [--reference REF/run.json] [--resolution 10] \
    [--max-temp 80] [--gate-wait 120] [--lp-threads 4] [--busy-margin 1]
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
- **Machine conditions.** A desktop is never idle, so nothing waits for a low load average.
  Before each job the runner waits, at most `--gate-wait` s (120), for the CPU package to cool
  below `--max-temp` (80 C: a few degrees over this laptop's ~73 C idle, under the 79-88 C a
  heavy job leaves); then the job runs either way and the record says `hot_start`.
  `--max-load` adds a (bounded) load wait if you want one. Every job records load and
  temperature before and after, and its CPU time: the engine's (with llvmpipe's threads), the
  Xvfb server's, and everyone else's (`/proc/stat` minus those two), as cores. A job whose
  other processes used more than the background measured at the start (10 s) plus
  `--busy-margin` (1 core) is flagged `busy`; the bridge runs such a leg again.
- **llvmpipe threads.** `LP_NUM_THREADS` is pinned (`--lp-threads`, default 4, the
  i5-1135G7's physical cores) and recorded, so every build rasterises with the same thread
  count whatever Mesa would pick from the SMT siblings and the load. `0` leaves it unset.
- **Frozen suite.** A scored `run` with tiers refuses an unfrozen `suite.toml`, unless
  `--allow-unfrozen` is given (the results are then stamped `frozen=false`).
- **Identity.** Every record carries the suite hash, a hash of the engine-side files
  (`scenes/`, `harness.py`, `stats.py`, `search.py`, `alloc.py`, `engine_main.py`,
  `safety.py`) and the gauntlet2 git commit (`-dirty` if it has local changes). `compare` and
  `--reference` refuse runs that differ in suite hash, engine-files hash, smoke, frozen,
  profile or host. They do not refuse a different commit: a README or host-side change does
  not change what was measured, and the engine-files hash says whether anything did.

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
- The modal bin is the fullest 250 us bin, binned on integer microseconds (`us // 250`); ties
  go to the lower bin, and the bin's centre is reported.
- 1% low FPS is 1000 / the mean of the slowest ceil(n/100) frames.
- Tail share is the fraction of the window's time spent in frames longer than 2x the median.
- Spikes are frames longer than 3x the median, recorded as `[index, ms, gcN]`.
- For B scenes, event frames (the burst frame and the next `event_k` = 2) are reported apart
  from the quiet frames.
- `compare` reports, per scene, the median over legs of each leg's P50/P95/P99, and a
  hierarchical bootstrap CI on the % change (2000 replicates): each replicate draws each
  side's legs with replacement, block-resamples each drawn leg's frames (60-frame blocks, so a
  tick every 6 frames stays inside a block) and applies the same median-over-legs estimator.
  Variance between legs (heat, load, run order) therefore widens the CI; pooling frames would
  hide it. With two or three legs a side the CI is coarse, and honestly so. A result is "no
  change" when the CI holds 0, or when |delta| is inside the A/A noise floor (the spread of
  the A legs, or the `--aa` run).

Tests: `tests/unit/gauntlet2_stats_test.py` checks hand-computed percentiles, the modal bin,
1% low, tail share, spikes, the event split and both bootstraps. The leg bootstrap is
checked on legs that differ only between legs (the CI must hold 0 around the +9.09% point), a
degenerate case (the CI is exactly the shift) and a consistent 3% shift (resolved). `tests/unit/gauntlet2_search_test.py` runs the search against fake measurers with a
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
- **The tick.** Their 100 ms simulation work runs from the frame hook every 6 frames (100 ms
  at the 60 FPS budget), not from a 100 ms `mcrfpy.Timer`. With a Timer, the share of frames
  carrying a tick fell as a build got faster: a build at 2 ms frames had a tick in 1 frame of
  50, its P95 never saw one, and its N* was set by the 3-strikes rule instead. Every 6 frames,
  every build's P95 includes the tick. The tick's cost is reported as op part `tick`. The
  spec's "M queries per frame" for S4/S5 is not used: the S scenes have to be the old trials
  for the Gauntlet view to mean anything.
- Every object's random properties come from its own RNG, seeded from (scene seed, object
  index), and the tick's choices from a separate one, so object i is the same object at any
  count and a search's history does not change the scene it measures.

### Capacity and the Gauntlet view

The capacity scenes (D7) are S1, S2, C2 at k = 5%, and S6. The Capacity Score is their
geometric mean. S3, S4 and S5 are searched as well, but only for the Gauntlet view: every old
trial gets a level. They are not part of the score. S3 (GRID TITAN) left the score because on
llvmpipe its side is capped by memory (810, the old trial's own `mem_predict` stop) before
the budget, so it would add a constant; its bound is reported in the view. The score mixes units (elements,
entities, grid side, animations), so read it as a ratio between runs, not as a count of
objects.

A probe works like this:
1. `set_count(n)` grows or shrinks the live objects incrementally. The time this takes is
   recorded but is outside the window. RSS is checked after it and again after the settle
   frames (render textures are made at first draw).
2. 60 settle frames, then a 300-frame window (about 5 s at the budget), capped at 15 s.
3. The probe passes unless a rule fails it, and the rule is recorded (`fail_rule`): `p95`
   (P95 over 16.667 ms), `hard_cap` (3 frames over 100 ms, the old Gauntlet's hard cap; the
   window ends there), `time_cap` (the window hit its time cap), `mem_rss` (RSS ceiling).
   Each probe also reports its frames over 100 ms (`strikes_100ms`).

The search: from the start (n0, or a warm start), multiply by 2 (cold) or 1.26 (warm) until
a probe fails, bisect until the bracket is one resolution step wide, confirm N* 2 of 3 (step
down one resolution step while it does not hold), then try one step above it the same way,
moving up while that holds. `n_star` is the live `count()` at N* (the request is kept as
`n_star_requested`).

Each result has a `bound`, from the rule that failed the nearest probe above N*:
- `budget`: P95 broke the budget (the normal case).
- `strikes`: the 3-strikes rule ended it.
- `time_cap`: the window could not finish in its time cap.
- `memory`: an RSS refusal.
- `cap`: `max_n` passed, so N* is a lower bound.
- `floor`: even n = 1 failed.
`fail_rules` counts every failed probe by rule.

C2 removes the oldest entities with `pop(0)`, which shifts the vector: O(P) per removal.
Destroy and create are timed apart (op parts), and the report says when destroying costs
more than half the frame at N*.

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
- **RSS ceiling.** After every `set_count`, and again after the settle frames, a probe above
  `--rss-mb` (default 3000) is refused and counted as a fail. A fixed tier above the ceiling
  (either time) fails the job.
- **Predicted footprint.** `predict_bytes()` lowers `max_n` before anything is allocated; a
  fixed S tier over the prediction fails the job before it is built; `calibrate` refuses to
  propose tiers past a scene's `max_n` or prediction; family A skips sizes predicted over
  the budget, saying so.
- **Time limits.** The 3-strike 100 ms hard cap and the window time caps end a hopeless probe
  early. Every job also has a timeout.

## Calibration (spec D4), not yet run

`runner.py calibrate --bin <reference build> --out CAL` runs, for each S/C/B scene, the same
capacity search as a scored run (P95 at 16.7 ms, the 3-strikes rule). It then writes
`CAL/calibration.toml` with proposed tiers:
- `[N/4, N, 4N]` for scenes whose tier is a count;
- the population P = N for C1/C2/B1/B2, whose tiers are fractions.

A proposal whose top tier would pass the scene's `max_n` or memory prediction (GRID TITAN's
4N would) is written as `REFUSED` and the command exits 1. It never edits `suite.toml`. Review the proposal, copy it in, set `frozen = true` and
`version = 1`. Run it on the reference machine, quiet, with the `llvmpipe` profile, on the
reference build (D10).

Estimated duration: 12 scenes x about 16 cold probes x 360 frames, about 6.5 s a probe near
the boundary: about **20 minutes**.

`--gc-frozen` (D8 diagnostic) calls `gc.collect(); gc.freeze()` after setup and after every
`set_count` / `set_tier`, so a window's collections see only the garbage made during it.

## Bridge (old Gauntlet vs Gauntlet 2)

```bash
# builds.txt: NAME=/path/to/mcrogueface lines, # comments
python3 tests/benchmarks/gauntlet2/bridge.py --builds-file builds.txt --out <DIR> \
    [--rounds 3] [--full] [--resolution 10] [--dry-run [--estimate-from DIR ...]] [--smoke] [--resume]
```

See the `bridge.py` docstring for the schedule. By default each build-round runs the six old
trials, each followed by Gauntlet 2's capacity search on the same scene, then C2's search:
the Capacity Score and the Gauntlet view. `--full` adds the fixed tiers and the C, B and A
families. Builds rotate every round and reverse on alternate trials. A search starts warm:
at the same build's N* from an earlier round, else at this round's old `max_load`. The old
legs run the old Gauntlet's own code from a copy made once under `<DIR>/old_tree`, so
`tests/benchmarks/baseline/gauntlet/` is never touched. Each Gauntlet 2 record
`<DIR>/runs/<build>.rN.json` is a valid `runner.py compare` input.

Conditions: the background CPU is measured at the start (10 s); each leg waits at most
`--gate-wait` (30 s) for the package to cool below 80 C, then runs; a leg whose other
processes used more than the background + `--busy-margin` (1 core) is run again
(`--busy-retries`, 1) and every attempt is kept. `--resume` continues a stopped bridge: legs
with a `.done.json` are read back, the old tree is verified against the schedule's digests
(never deleted), and it refuses if `suite.toml` or the engine-side files changed. Without
`--resume`, an existing schedule is refused.

`--dry-run` prints the schedule and an estimate: measured scored legs from `--estimate-from`
dirs where there are any, otherwise a model (startup from measured smoke legs; an old leg
~33 s; a search probe ~5 s, measured near the budget on X1; 9 probes warm, 14 cold; 10 s of
thermal wait a leg). For the four default builds (v060-sfml, b9-sfml, b9-sdl3,
master-sdl3):

| rounds | default (capacity) | `--full` |
|---|---|---|
| 2 | 104 legs, ~1.5 h | 256 legs, ~4.9 h |
| 3 | 156 legs, ~2.2 h | 384 legs, ~7.4 h |

A `--smoke` bridge (1 round, 5 builds, 65 legs) measured: old legs 1.55 s, searches 0.4 s
(the engine's start-up and a few frames), about 1 minute of leg time; the rest was thermal
waits.

Calibrate and freeze `suite.toml` before a `--full` bridge, so its tier numbers are the ones
used from then on. The capacity searches and the Gauntlet view do not depend on the tiers.
