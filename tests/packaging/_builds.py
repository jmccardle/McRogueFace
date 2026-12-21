"""Which builds the packaging tests package (#731). A helper, not a test (leading underscore).

The Linux build is the engine running the test: run_tests.py runs every test with
MCRF_BUILD_DIR's binary (build/ by default, build-sdl3/ in `make sdl3-test`), so a packaging
test packages the build the suite is testing, whichever backend it has. A debug, sanitizer or
hooks build is refused by package-engine itself; their suites pass --exclude=packaging.

The Windows build is MCRF_WINDOWS_BUILD_DIR (build-windows/ by default; build-windows-sdl3/
for the SDL3 backend), which run_tests.py makes absolute before it runs anything. The web
build is MCRF_WEB_BUILD_DIR the same way: the game-shell build the release WASM zip is made
from (build-wasm-game/ by default; build-wasm-game-sdl3/ for the SDL3 backend).

What a backend links is never written down here: the tests read it from the binaries, as
runtime.py does.
"""
import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ENGINE = Path(sys.executable).resolve()
ENGINE_DIR = ENGINE.parent
WINDOWS_DIR = Path(os.environ.get("MCRF_WINDOWS_BUILD_DIR") or ROOT / "build-windows").resolve()
WEB_DIR = Path(os.environ.get("MCRF_WEB_BUILD_DIR") or ROOT / "build-wasm-game").resolve()
