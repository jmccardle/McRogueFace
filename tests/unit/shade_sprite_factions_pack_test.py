"""shade_sprite with the paid Puny Characters pack: the asset-dependent half of
shade_sprite_factions_test.py (#717).

Runs that file with REQUIRE_PACK set: the library must find the pack (a failure otherwise),
and the species, layer and role-assignment checks that need its files run. The pack is a
purchased asset outside the repository: set MCRF_PUNY_CHARACTERS_DIR to its
"Individual Spritesheets" directory. The test is listed in tests/run_tests.py's
EXTERNAL_INPUTS on that variable: unset, the runner reports it as SKIP, by name.
"""
import os
import runpy

runpy.run_path(os.path.join(os.path.dirname(os.path.abspath(__file__)),
                            "shade_sprite_factions_test.py"),
               init_globals={"REQUIRE_PACK": True}, run_name="__main__")
