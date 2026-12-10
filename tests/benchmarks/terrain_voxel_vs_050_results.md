# terrain + voxels: 0.5.0 (81efaee5) vs int/0.6.0-trial (#618 + #619 + #107)

Host arecibo (i5-1135G7, Iris Xe; throttles at 85-94 C). Both trees Release (same CMake config, frame pointers on),
built -j4. Script `terrain_voxel_vs_050.py`, driver `run_terrain_voxel_vs_050.py`, tables by
`summarize_terrain_voxel_vs_050.py`. Real rendered frames in a window (windowed, vsync and frame limit off).
Frame time = wall time between two engine frames; p50/p95 are the median over 3 reps of each rep's p50/p95.
Order per rep: 0.5.0 (A) -> int -> 0.5.0 (B). NOISY = |A-B| > |int - mean(A,B)| on p50.

## Caveats (read these first)
- Gate v2 (idle >= 90% over 10 s and package temp < 70 C) was MET before every leg (gate waits 80-500 s).
  The machine then heats during the leg: every leg ended at 79-90 C with thousands of package throttle events
  (per-leg numbers are in the driver summary json). Int legs run 2-2.5x longer than 0.5.0 legs (21 scenarios vs 9:
  0.5.0 has no chunk_size/culling modes) so they run hotter on average; a small int-slower result (<= ~5%) may be thermal.
- iGPU: 600 measured frames (+60 warm-up). llvmpipe: 300 (+30), because 512^2 terrain is 70-80 ms/frame there.
- "upload bytes" is a counter only in the int tree (voxel_upload_bytes). 0.5.0 has no such counter: not measured.
- GL renderer verified from the live context: "Mesa Intel(R) Iris(R) Xe Graphics (TGL GT2)" / "llvmpipe (LLVM 19.1.7, 256 bits)".
- The first per-process scenario (iGPU rep1 int) shows the heat-soak effect; later scenarios start hot (70-89 C).
- draws/vis/culled columns are the int tree's get_metrics() mesh_terrain_draws / mesh_chunks_visible / mesh_chunks_culled medians.
  Default chunk size is 16 (e.g. 384^2 -> 576 chunks); c32 = chunk_size 32.

## iGPU (Iris Xe, real driver)
| scenario | 0.5.0 A p50/p95 | int p50/p95 | 0.5.0 B p50/p95 | int vs 0.5.0 (p50) | draws / vis / culled (int) | upload B/frame 0.5.0 -> int | flag |
|---|---|---|---|---|---|---|---|
| terrain-160-fixed-default | 1.02/2.06 | 1.00/1.99 | 1.03/2.04 | -2.4% | 1.0 / 100.0 / 0.0 |  |  |
| terrain-160-fixed-c32cull | n/a | 1.03/2.17 | n/a | (no 0.5.0 counterpart) | 1.0 / 25.0 / 0.0 |  |  |
| terrain-160-fixed-c32nocull | n/a | 1.02/2.24 | n/a | (no 0.5.0 counterpart) | 1.0 / 25.0 / 0.0 |  |  |
| terrain-160-orbit-default | 0.99/2.17 | 0.94/2.07 | 1.05/2.29 | -8.1% | 8.0 / 58.0 / 42.0 |  |  |
| terrain-160-orbit-c32cull | n/a | 0.95/2.07 | n/a | (no 0.5.0 counterpart) | 4.0 / 16.0 / 9.0 |  |  |
| terrain-160-orbit-c32nocull | n/a | 1.02/2.21 | n/a | (no 0.5.0 counterpart) | 1.0 / 25.0 / 0.0 |  |  |
| terrain-384-fixed-default | 2.50/4.08 | 2.46/3.78 | 2.44/3.88 | -0.3% | 1.0 / 576.0 / 0.0 |  | NOISY |
| terrain-384-fixed-c32cull | n/a | 2.40/3.78 | n/a | (no 0.5.0 counterpart) | 1.0 / 144.0 / 0.0 |  |  |
| terrain-384-fixed-c32nocull | n/a | 2.47/3.90 | n/a | (no 0.5.0 counterpart) | 1.0 / 144.0 / 0.0 |  |  |
| terrain-384-orbit-default | 2.53/3.90 | 1.58/2.85 | 2.50/4.30 | -37.2% | 18.0 / 283.0 / 293.0 |  |  |
| terrain-384-orbit-c32cull | n/a | 1.66/2.94 | n/a | (no 0.5.0 counterpart) | 9.0 / 77.5 / 66.5 |  |  |
| terrain-384-orbit-c32nocull | n/a | 2.40/3.72 | n/a | (no 0.5.0 counterpart) | 1.0 / 144.0 / 0.0 |  |  |
| terrain-512-fixed-default | 3.60/5.07 | 3.55/4.93 | 3.76/5.35 | -3.5% | 1.0 / 1024.0 / 0.0 |  | NOISY |
| terrain-512-fixed-c32cull | n/a | 3.74/5.04 | n/a | (no 0.5.0 counterpart) | 1.0 / 256.0 / 0.0 |  |  |
| terrain-512-fixed-c32nocull | n/a | 3.77/5.02 | n/a | (no 0.5.0 counterpart) | 1.0 / 256.0 / 0.0 |  |  |
| terrain-512-orbit-default | 3.73/5.13 | 2.10/3.44 | 3.77/5.76 | -44.2% | 24.0 / 492.0 / 532.0 |  |  |
| terrain-512-orbit-c32cull | n/a | 2.41/3.72 | n/a | (no 0.5.0 counterpart) | 12.0 / 131.0 / 125.0 |  |  |
| terrain-512-orbit-c32nocull | n/a | 3.79/5.20 | n/a | (no 0.5.0 counterpart) | 1.0 / 256.0 / 0.0 |  |  |
| voxel-static | 1.10/1.94 | 0.97/2.23 | 1.07/1.94 | -10.9% | 0.0 / 0.0 / 0.0 | n/a -> 0 |  |
| voxel-edit1 | 3.65/5.36 | 3.74/5.46 | 3.63/5.97 | +2.8% | 0.0 / 0.0 / 0.0 | n/a -> 2857248 |  |
| voxel-multi-edit1 | 5.32/9.49 | 4.04/7.08 | 5.40/9.81 | -24.6% | 0.0 / 0.0 / 0.0 | n/a -> 2857248 |  |

## llvmpipe (LIBGL_ALWAYS_SOFTWARE=1 under Xvfb)

| scenario | 0.5.0 A p50/p95 | int p50/p95 | 0.5.0 B p50/p95 | int vs 0.5.0 (p50) | draws / vis / culled (int) | upload B/frame 0.5.0 -> int | flag |
|---|---|---|---|---|---|---|---|
| terrain-160-fixed-default | 12.34/17.28 | 13.05/18.87 | 12.60/17.05 | +4.7% | 1.0 / 100.0 / 0.0 |  |  |
| terrain-160-fixed-c32cull | n/a | 14.60/19.21 | n/a | (no 0.5.0 counterpart) | 1.0 / 25.0 / 0.0 |  |  |
| terrain-160-fixed-c32nocull | n/a | 15.04/19.54 | n/a | (no 0.5.0 counterpart) | 1.0 / 25.0 / 0.0 |  |  |
| terrain-160-orbit-default | 16.59/19.81 | 11.36/14.62 | 16.59/20.70 | -31.5% | 8.0 / 57.0 / 43.0 |  |  |
| terrain-160-orbit-c32cull | n/a | 11.80/14.67 | n/a | (no 0.5.0 counterpart) | 4.0 / 16.0 / 9.0 |  |  |
| terrain-160-orbit-c32nocull | n/a | 12.63/15.63 | n/a | (no 0.5.0 counterpart) | 1.0 / 25.0 / 0.0 |  |  |
| terrain-384-fixed-default | 59.69/69.80 | 63.10/72.96 | 60.40/69.95 | +5.1% | 1.0 / 576.0 / 0.0 |  |  |
| terrain-384-fixed-c32cull | n/a | 63.16/73.46 | n/a | (no 0.5.0 counterpart) | 1.0 / 144.0 / 0.0 |  |  |
| terrain-384-fixed-c32nocull | n/a | 63.37/74.52 | n/a | (no 0.5.0 counterpart) | 1.0 / 144.0 / 0.0 |  |  |
| terrain-384-orbit-default | 48.51/56.01 | 24.20/30.97 | 48.20/56.42 | -49.9% | 18.0 / 283.0 / 293.0 |  |  |
| terrain-384-orbit-c32cull | n/a | 24.82/30.66 | n/a | (no 0.5.0 counterpart) | 9.0 / 77.5 / 66.5 |  |  |
| terrain-384-orbit-c32nocull | n/a | 31.93/37.54 | n/a | (no 0.5.0 counterpart) | 1.0 / 144.0 / 0.0 |  |  |
| terrain-512-fixed-default | 80.35/94.33 | 78.38/90.46 | 81.60/94.82 | -3.2% | 1.0 / 1024.0 / 0.0 |  |  |
| terrain-512-fixed-c32cull | n/a | 77.13/90.20 | n/a | (no 0.5.0 counterpart) | 1.0 / 256.0 / 0.0 |  |  |
| terrain-512-fixed-c32nocull | n/a | 75.64/87.89 | n/a | (no 0.5.0 counterpart) | 1.0 / 256.0 / 0.0 |  |  |
| terrain-512-orbit-default | 66.36/75.94 | 32.69/38.56 | 64.65/73.98 | -50.1% | 24.0 / 492.0 / 532.0 |  |  |
| terrain-512-orbit-c32cull | n/a | 33.01/41.20 | n/a | (no 0.5.0 counterpart) | 13.0 / 131.0 / 125.0 |  |  |
| terrain-512-orbit-c32nocull | n/a | 45.02/54.51 | n/a | (no 0.5.0 counterpart) | 1.0 / 256.0 / 0.0 |  |  |
| voxel-static | 4.21/7.25 | 4.07/6.08 | 4.24/6.37 | -3.8% | 0.0 / 0.0 / 0.0 | n/a -> 0 |  |
| voxel-edit1 | 7.37/9.91 | 7.21/10.45 | 7.29/10.28 | -1.6% | 0.0 / 0.0 / 0.0 | n/a -> 2857248 |  |
| voxel-multi-edit1 | 18.24/24.58 | 17.21/22.07 | 18.45/24.69 | -6.2% | 0.0 / 0.0 / 0.0 | n/a -> 2857248 |  |
