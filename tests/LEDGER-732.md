# Test ledger, Milestone C (#732)

Edits to existing tests, each with its reason.

## S5a, refactor/per-window-engine

- `tests/snapshots/api_surface.golden.txt`: regenerated (`MCRF_UPDATE_API_SNAPSHOT=1`). The 24
  `mcrfpy.automation` signatures gained `*, window: Window | None = None` (the plan's S5a API
  change); nothing else in the surface moved. New API, no check loosened.
