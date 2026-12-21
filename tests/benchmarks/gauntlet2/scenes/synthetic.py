"""X1: a synthetic scene whose cost is known, to validate the capacity search end to end.

Each frame busy-waits n x us_per_object microseconds in Python. With a base frame time b
(an empty scene's P95), the search should find N* close to (16.667 ms - b) / us_per_object.
Not part of the scored suite (suite.toml: scored = false)."""
import time

import mcrfpy

from . import Scene


class Synthetic(Scene):
    id = "X1"
    title = "synthetic_spin"
    family = "X"
    unit = "spin units"

    def setup(self):
        self.us = float(self.params.get("us_per_object", 10.0))
        self.n = 0
        bg = mcrfpy.Frame(pos=(0, 0), size=(self.ctx.width, self.ctx.height))
        bg.fill_color = mcrfpy.Color(13, 15, 20)
        self.ctx.root.append(bg)

    def set_count(self, n):
        self.n = max(0, int(n))

    def count(self):
        return self.n

    def on_frame(self, i):
        end = time.perf_counter_ns() + int(self.n * self.us * 1000)
        while time.perf_counter_ns() < end:
            pass
        return None


SCENES = [Synthetic]
