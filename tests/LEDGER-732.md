# Test ledger: Milestone C (#732)

Edits to existing tests and to the test runner, with the reason for each.

## S4a: tray icon (feat/tray)

- `tests/integration/null_backend_test.py`: the probe also expects `Tray()` to raise
  RuntimeError naming the null backend (the null build has no window system, so no tray).
  An addition; nothing it checked before changed.
- `tests/run_tests.py`: `SLOW_TESTS["integration/tray_test.py"] = 60`. The new test starts 8
  windowed child engines that load GTK (5-10 s alone), over the 10 s default.
- `tests/packaging/issue_525_linux_closure_packaged_test.py`: the "README.md documents every
  package the gate installs" check now covers `RECOMMENDED_PACKAGES` and the new
  `OPTIONAL_PACKAGES` too (the gate installs both; it checked only the first two lists).
- `tests/unit/api_surface_snapshot_test.py`: `Tray`, `TrayEntry` and `TrayMenu` are listed in
  `EXPERIMENTAL_TYPES` (new with this milestone; the freeze decision is a reviewer's), and
  `tests/snapshots/api_surface.golden.txt` is re-baselined: the three types and the
  `mcrfpy.trays` module attribute are added, nothing else changed.
