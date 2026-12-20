# #731 ledger: what changed under the SDL3 milestone, and why

Tracked on `milestone/sdl3`; the docs step (B11) folds it into the merge commit and the wiki,
then deletes it. Procedure: plan section 4.4 (akb #1330). A row is entered only with a cause
that was demonstrated, never assumed. `shot_diff.py` is never given a tolerance.

Each branch appends rows under its own heading in each table, so parallel branches merge
without conflicts.

## 1. Shots that differ

Cause classes: C1 interpolation last-bit, C2 edge pixel, C3 3D shader port, C4 defect fixed
in the new backend, C5 intended change.

| Shot | Pixels differing | Max channel delta | Class | Evidence | Branch / reviewer |
|---|---|---|---|---|---|

## 2. Tests edited

Reason classes: dialect port, env var rename, SFML-only reference removed, packaging set,
backend name in text.

| File | What changed | Reason class | Commit |
|---|---|---|---|

## 3. Tests added

| File | What it pins | Branch |
|---|---|---|
