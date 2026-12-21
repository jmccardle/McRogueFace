# Third-Party Licenses

McRogueFace itself is MIT-licensed; see [LICENSE.md](LICENSE.md). Its packages contain the
third-party software and assets below, each under its own license. Every package carries this
file and `LICENSE.md` at its root: the engine's Linux, Windows and web (WASM) packages, and
every game packaged with `mcrogueface -m mcrf_project dist`, since a game ships the engine.
Windows packages also carry `PYTHON-LICENSE.txt`, python.org's own notice for the CPython
build they contain. A game's own license is the game's business.

What a package does **not** contain is not listed here: on Linux, the system libraries the
engine uses from the host (glibc, libstdc++, FreeType, X11, zlib; the X11 extension libraries,
OpenGL, ALSA and, when present, PulseAudio, PipeWire and Wayland, which SDL loads at run time;
and those the Python
extension modules load: OpenSSL, libffi, SQLite, bzip2, xz, zstd, ncurses, readline, gdbm,
libuuid); on Windows, the operating system's own DLLs. Their notices
come with the system. The Linux host libraries are provided by the host's distribution: their
versions are whatever it installs, McRogueFace does not pin them, and the distribution keeps
them patched. Expat and libmpdec are not host libraries on any platform, CPython's own copies
are compiled in (see `expat`, `mpdecimal`).

## Summary

The **Entry** is the stable identifier used below and in the shipped-libraries table.

| Entry | Component | Version | License | Ships in |
|---|---|---|---|---|
| `cpython` | CPython (interpreter, standard library, extension modules) | 3.15.3 | PSF-2.0, and the licenses of the software it incorporates | all |
| `cpython-windows` | python.org's Windows build of CPython (`python315.dll`, `python3.dll`, `*.pyd`) | 3.15.3 | PSF-2.0; see `PYTHON-LICENSE.txt` | Windows |
| `msvc-runtime` | Microsoft Visual C++ runtime (`vcruntime140.dll`, `vcruntime140_1.dll`) | as python.org ships it | Microsoft Distributable Code; see `PYTHON-LICENSE.txt` | Windows |
| `openssl` | OpenSSL (`libssl-3.dll`, `libcrypto-3.dll`) | 3.5.10 | Apache-2.0; see `PYTHON-LICENSE.txt` | Windows |
| `libffi` | libffi (`libffi-8.dll` on Windows) | Windows: 3.4.4; web: 3.4.6 | MIT | Windows, web |
| `sqlite` | SQLite | Windows: 3.53.4; web: 3.39.0 | public domain | Windows, web |
| `expat` | Expat XML parser (CPython's bundled copy, compiled into `pyexpat`) | 2.11.0 | MIT | all |
| `mpdecimal` | mpdecimal's libmpdec (compiled into CPython's `_decimal`) | Linux: 2.5.1 (CPython's bundled copy); Windows: 4.0.0; web: 4.0.1 | BSD-2-Clause | all |
| `xz` | XZ Utils' liblzma (compiled into python.org's `_lzma.pyd`) | 5.8.1 | 0BSD | Windows |
| `zstd` | Zstandard (compiled into python.org's `_zstd.pyd`) | 1.6.0 | BSD-3-Clause; see `PYTHON-LICENSE.txt` | Windows |
| `sfml-port` | Engine code ported from SFML 2.6 (`src/render/Geometry`, `src/render/text/`), compiled into the engine | from SFML 2.6.2 | zlib/libpng | all |
| `freetype` | FreeType | Windows: 2.14.3; web: 2.13.3 (Emscripten 5.0.0's port) | FreeType License (FTL) | Windows, web |
| `libtcod` | libtcod, fork `jmccardle/libtcod-headless` | 2.2.2 plus fork commits | BSD-3-Clause | all |
| `lodepng` | LodePNG (compiled into libtcod) | 20180611 | zlib | Linux, Windows |
| `utf8proc` | utf8proc (compiled into libtcod) | 2.11.3 | MIT, Unicode data under the Unicode License | Linux, Windows |
| `stb` | stb_image, stb_image_write, stb_truetype (in the engine and libtcod) | stb_image 2.28, stb_image_write 1.16, stb_truetype 1.20 | MIT or public domain | all |
| `zlib` | zlib (`libz.dll` on Windows) and zlib-ng (in python.org's `python315.dll`) | Windows: zlib 1.3.1.2 (libtcod's pinned copy) and zlib-ng 2.2.5; web: 1.3.1 | zlib | Windows, web |
| `nlohmann-json` | JSON for Modern C++ | 3.12.0 | MIT | all |
| `rapidxml` | RapidXML, `Fe-Bell/RapidXML` | 1.17 | Boost-1.0 or MIT | all |
| `cgltf` | cgltf | 1.15 | MIT | all |
| `glad` | glad OpenGL loader and Khronos `khrplatform.h` | glad 0.1.36 | generated code; `khrplatform.h` under the Khronos MIT-style license | Linux, Windows |
| `libghostty-vt` | libghostty-vt (Ghostty) and the code compiled into it | vt-1.0.1 plus fork commits | MIT, and the licenses listed in its section | all |
| `mingw-w64` | MinGW-w64 runtime: the C runtime startup code in every MinGW-built binary, and `libwinpthread-1.dll` | 12.0.0 | ZPL-2.1; winpthreads MIT and BSD-3-Clause | Windows |
| `gcc-runtime` | libstdc++ and libgcc, linked statically into the MinGW-built binaries | GCC 14 | GPL-3.0 with the GCC Runtime Library Exception | Windows |
| `sdl3` | SDL 3, with HIDAPI, yuv2rgb and SunPro libm code compiled in | 3.4.22 | zlib; HIDAPI and yuv2rgb BSD-3-Clause; libm the SunPro notice | all (the web build links no HIDAPI or libm code) |
| `sdl3-mixer` | SDL_mixer 3 (its built-in decoders only) | 3.2.6 | zlib | all |
| `dr-libs` | dr_flac and dr_mp3 (compiled into SDL_mixer 3) | dr_flac 0.13.5, dr_mp3 0.7.5 | public domain or MIT-0 | all |
| `stb-vorbis` | stb_vorbis (compiled into SDL_mixer 3) | 1.25 | MIT or public domain | all |
| `bzip2` | bzip2 (Emscripten port; on Windows in python.org's `_bz2.pyd`) | Windows: 1.0.8; web: 1.0.6 | bzip2 license (BSD-style) | Windows, web |
| `emscripten` | Emscripten runtime: its JavaScript and system libraries, musl libc, dlmalloc, libc++, libc++abi, compiler-rt | Emscripten 5.0.0 | MIT / NCSA; musl MIT; dlmalloc public domain (CC0); LLVM parts Apache-2.0 WITH LLVM-exception | web |
| `mcrogueface-mono` | McRogueFace Mono typeface (a modified JuliaMono) | from JuliaMono 0.63.2 | SIL OFL 1.1 | all |
| `kenney-tiny-dungeon` | Kenney's Tiny Dungeon tileset (`assets/kenney_tinydungeon.png`) | n/a | CC0-1.0 | all |
| `splat-sound` | "Various Mushy Impacts or Wet Splats", Freesound 394872 (`assets/sfx/splat1.ogg`, an excerpt) | n/a | CC0-1.0 | all |
| `sample-models` | McRogueFace's sample glTF models (`assets/models/crystal.glb`, `sprout.glb`) | generated by `tools/build_sample_models.py` | MIT (McRogueFace's own work; see `LICENSE.md`) | all |

"all" means the Linux, Windows and web packages. Versions are those of the submodules
(`modules/`), the dependency build scripts (`tools/build_deps*.sh`) and the Emscripten release
the packages are built with.

## Shipped libraries

Every shared library a package contains, by path from the package root, and its entry.
`tests/packaging/license_notices_packaged_test.py` and `license_notices_windows_test.py` fail
when a package ships a library this table does not cover.

The web package is a single `.wasm`, which keeps no record of what it was linked from. Its
**Web** rows cover what the linker put into it instead, as the web build's link map
(`mcrogueface.linkmap`) names it: every static library member, object, Emscripten port and
Emscripten system library, the File column a glob on the input's file name with the archive
member in parentheses. The engine's own objects are not listed. `tools/license_notices.py
<build> web-build` checks a web build against them; `make package-web` runs it before it
packages, and `tests/packaging/license_notices_web_test.py`
fails when a row is missing. SDL_mixer 3's decoders are listed by member, so a decoder that
appears in a new build has to be listed (and licensed) before the build packages.

| Package | File | Entry |
|---|---|---|
| Linux | `lib/libpython3.*.so.1.0` | `cpython` |
| Linux | `lib/Python/lib.linux-*/*.so` | `cpython` |
| Linux | `lib/libSDL3.so.*` | `sdl3` |
| Linux | `lib/libSDL3_mixer.so.*` | `sdl3-mixer` |
| Linux | `lib/libtcod.so.*` | `libtcod` |
| Windows | `python3*.dll` | `cpython-windows` |
| Windows | `lib/Python/DLLs/*.pyd` | `cpython-windows` |
| Windows | `vcruntime140*.dll` | `msvc-runtime` |
| Windows | `lib/Python/DLLs/libssl-*.dll` | `openssl` |
| Windows | `lib/Python/DLLs/libcrypto-*.dll` | `openssl` |
| Windows | `lib/Python/DLLs/libffi-*.dll` | `libffi` |
| Windows | `lib/Python/DLLs/sqlite3.dll` | `sqlite` |
| Windows | `SDL3.dll` | `sdl3` |
| Windows | `SDL3_mixer.dll` | `sdl3-mixer` |
| Windows | `libtcod.dll` | `libtcod` |
| Windows | `libz.dll` | `zlib` |
| Windows | `libwinpthread-1.dll` | `mingw-w64` |
| Web | `libpython3.*.a(*)` | `cpython` |
| Web | `Hacl_*.o` | `cpython` |
| Web | `Lib_Memzero0.o` | `cpython` |
| Web | `libexpat.a(*)` | `expat` |
| Web | `libmpdec.a(*)` | `mpdecimal` |
| Web | `libffi.a(*)` | `libffi` |
| Web | `libsqlite3.a(*)` | `sqlite` |
| Web | `libbz2.a(*)` | `bzip2` |
| Web | `libz.a(*)` | `zlib` |
| Web | `libfreetype.a(*)` | `freetype` |
| Web | `libtcod.a(*)` | `libtcod` |
| Web | `libghostty-vt.a(*)` | `libghostty-vt` |
| Web | `libSDL3.a(*)` | `sdl3` |
| Web | `libSDL3_mixer.a(SDL_mixer*.c.o)` | `sdl3-mixer` |
| Web | `libSDL3_mixer.a(decoder_wav.c.o)` | `sdl3-mixer` |
| Web | `libSDL3_mixer.a(decoder_raw.c.o)` | `sdl3-mixer` |
| Web | `libSDL3_mixer.a(decoder_sinewave.c.o)` | `sdl3-mixer` |
| Web | `libSDL3_mixer.a(decoder_drflac.c.o)` | `dr-libs` |
| Web | `libSDL3_mixer.a(decoder_drmp3.c.o)` | `dr-libs` |
| Web | `libSDL3_mixer.a(decoder_stb_vorbis.c.o)` | `stb-vorbis` |
| Web | `libc.a(*)` | `emscripten` |
| Web | `libc-*.a(*)` | `emscripten` |
| Web | `libc++*.a(*)` | `emscripten` |
| Web | `libcompiler_rt*.a(*)` | `emscripten` |
| Web | `libdlmalloc*.a(*)` | `emscripten` |
| Web | `libGL*.a(*)` | `emscripten` |
| Web | `libhtml5.a(*)` | `emscripten` |
| Web | `libsockets.a(*)` | `emscripten` |
| Web | `libnoexit.a(*)` | `emscripten` |
| Web | `libstubs*.a(*)` | `emscripten` |

## Shipped assets

Every file in a package's `assets/` directory (in the web package, every `/assets/` file
preloaded into `mcrogueface.data`), and its entry. These are the engine's assets, the files
`cmake/engine_assets.txt` lists; the same tests, and `tools/smoke_package.py` on every release
artifact, fail when an engine package ships an asset file without a row here. A game's own
assets are the game's business.

| File | Entry |
|---|---|
| `assets/McRogueFaceMono-Regular.ttf` | `mcrogueface-mono` |
| `assets/McRogueFaceMono-OFL.txt` | `mcrogueface-mono` |
| `assets/kenney_tinydungeon.png` | `kenney-tiny-dungeon` |
| `assets/tinydungeon.tsx` | `kenney-tiny-dungeon` |
| `assets/sfx/splat1.ogg` | `splat-sound` |
| `assets/models/crystal.glb` | `sample-models` |
| `assets/models/sprout.glb` | `sample-models` |

## Where each component is

* **Linux** (`McRogueFace-<version>-Linux.tar.gz`): the `mcrogueface` binary has JSON for Modern C++, RapidXML, cgltf, glad, libghostty-vt, stb_image and stb_image_write compiled in. `lib/`
  holds CPython, libtcod (with LodePNG, utf8proc and stb_truetype compiled in), SDL 3
  (`libSDL3.so.0`, with HIDAPI, yuv2rgb and SunPro libm code compiled in) and SDL_mixer 3
  (`libSDL3_mixer.so.0`, with dr_flac, dr_mp3 and stb_vorbis compiled in).
* **Windows** (`McRogueFace-<version>-Windows.zip`): built with MinGW-w64 (GCC 14), except
  python.org's CPython build, which is built with Microsoft Visual C++. `mcrogueface.exe` has
  the same code compiled in as on Linux plus FreeType 2.14.3 (built from `modules/freetype`),
  libstdc++, libgcc and the MinGW-w64 C runtime startup code. `libtcod.dll` contains LodePNG,
  utf8proc and stb_truetype. `SDL3.dll` (HIDAPI, yuv2rgb and SunPro libm code compiled in) and
  `SDL3_mixer.dll` (dr_flac, dr_mp3 and stb_vorbis compiled in) are MinGW builds of the
  submodules.
* **Web** (`McRogueFace-<version>-WASM.zip`): `mcrogueface.wasm` and `mcrogueface.js` hold the
  engine, CPython built for Emscripten (with its Expat, libmpdec, libffi and HACL* code),
  libtcod's FOV, path, noise, BSP and heightmap code (the linker takes none of LodePNG, utf8proc
  or stb_truetype into the web build), stb_image and stb_image_write, JSON for Modern C++,
  RapidXML, cgltf, libghostty-vt, SDL 3 (`libSDL3.a`; its yuv2rgb code is linked, its HIDAPI and
  libm code are not) and SDL_mixer 3 (`libSDL3_mixer.a`, with dr_flac, dr_mp3 and stb_vorbis),
  both built for Emscripten from the submodules (`tools/build_deps_wasm.sh`) and linked
  statically, and Emscripten's ports of FreeType, zlib, bzip2 and SQLite, with Emscripten's
  runtime. `mcrogueface.data` holds the Python standard library, the scripts and the assets, the
  engine font and its license among them. The Web rows above list what the linker took, from the
  build's link map.

## Software

<a id="cpython"></a>
### CPython

* Version 3.15.3, from https://github.com/python/cpython (the `modules/cpython` submodule, tag
  `v3.15.3`). On Linux and the web it is built from that source; on Windows the package holds
  python.org's embeddable build of the same release, see `cpython-windows`.
* The packages hold the interpreter, its extension modules and the standard library less the
  test suites, IDLE, tkinter and turtledemo. The standard library's bundled `ensurepip` wheel
  (pip) carries its own license files, and those of the libraries pip vendors, inside the
  wheel.
* CPython compiles in software under other licenses; the incorporated-software notices from
  its `Doc/license.rst` follow its license below, unchanged. Some of them cover code our
  packages leave out (test suites, other platforms' modules), and the Linux build takes zlib,
  OpenSSL and libffi from the host. HACL\* (the hash functions behind `hashlib`), which that
  list does not name, follows them.
* McRogueFace's embedding code was written from the embedding examples in Python's
  documentation, which are available under the Zero-Clause BSD license reproduced in the text
  below.

#### CPython's LICENSE

    A. HISTORY OF THE SOFTWARE
    ==========================

    Python was created in the early 1990s by Guido van Rossum at Stichting
    Mathematisch Centrum (CWI, see https://www.cwi.nl) in the Netherlands
    as a successor of a language called ABC.  Guido remains Python's
    principal author, although it includes many contributions from others.

    In 1995, Guido continued his work on Python at the Corporation for
    National Research Initiatives (CNRI, see https://www.cnri.reston.va.us)
    in Reston, Virginia where he released several versions of the
    software.

    In May 2000, Guido and the Python core development team moved to
    BeOpen.com to form the BeOpen PythonLabs team.  In October of the same
    year, the PythonLabs team moved to Digital Creations, which became
    Zope Corporation.  In 2001, the Python Software Foundation (PSF, see
    https://www.python.org/psf/) was formed, a non-profit organization
    created specifically to own Python-related Intellectual Property.
    Zope Corporation was a sponsoring member of the PSF.

    All Python releases are Open Source (see https://opensource.org for
    the Open Source Definition).  Historically, most, but not all, Python
    releases have also been GPL-compatible; the table below summarizes
    the various releases.

        Release         Derived     Year        Owner       GPL-
                        from                                compatible? (1)

        0.9.0 thru 1.2              1991-1995   CWI         yes
        1.3 thru 1.5.2  1.2         1995-1999   CNRI        yes
        1.6             1.5.2       2000        CNRI        no
        2.0             1.6         2000        BeOpen.com  no
        1.6.1           1.6         2001        CNRI        yes (2)
        2.1             2.0+1.6.1   2001        PSF         no
        2.0.1           2.0+1.6.1   2001        PSF         yes
        2.1.1           2.1+2.0.1   2001        PSF         yes
        2.1.2           2.1.1       2002        PSF         yes
        2.1.3           2.1.2       2002        PSF         yes
        2.2 and above   2.1.1       2001-now    PSF         yes

    Footnotes:

    (1) GPL-compatible doesn't mean that we're distributing Python under
        the GPL.  All Python licenses, unlike the GPL, let you distribute
        a modified version without making your changes open source.  The
        GPL-compatible licenses make it possible to combine Python with
        other software that is released under the GPL; the others don't.

    (2) According to Richard Stallman, 1.6.1 is not GPL-compatible,
        because its license has a choice of law clause.  According to
        CNRI, however, Stallman's lawyer has told CNRI's lawyer that 1.6.1
        is "not incompatible" with the GPL.

    Thanks to the many outside volunteers who have worked under Guido's
    direction to make these releases possible.


    B. TERMS AND CONDITIONS FOR ACCESSING OR OTHERWISE USING PYTHON
    ===============================================================

    Python software and documentation are licensed under the
    Python Software Foundation License Version 2.

    Starting with Python 3.8.6, examples, recipes, and other code in
    the documentation are dual licensed under the PSF License Version 2
    and the Zero-Clause BSD license.

    Some software incorporated into Python is under different licenses.
    The licenses are listed with code falling under that license.


    PYTHON SOFTWARE FOUNDATION LICENSE VERSION 2
    --------------------------------------------

    1. This LICENSE AGREEMENT is between the Python Software Foundation
    ("PSF"), and the Individual or Organization ("Licensee") accessing and
    otherwise using this software ("Python") in source or binary form and
    its associated documentation.

    2. Subject to the terms and conditions of this License Agreement, PSF hereby
    grants Licensee a nonexclusive, royalty-free, world-wide license to reproduce,
    analyze, test, perform and/or display publicly, prepare derivative works,
    distribute, and otherwise use Python alone or in any derivative version,
    provided, however, that PSF's License Agreement and PSF's notice of copyright,
    i.e., "Copyright (c) 2001 Python Software Foundation; All Rights Reserved"
    are retained in Python alone or in any derivative version prepared by Licensee.

    3. In the event Licensee prepares a derivative work that is based on
    or incorporates Python or any part thereof, and wants to make
    the derivative work available to others as provided herein, then
    Licensee hereby agrees to include in any such work a brief summary of
    the changes made to Python.

    4. PSF is making Python available to Licensee on an "AS IS"
    basis.  PSF MAKES NO REPRESENTATIONS OR WARRANTIES, EXPRESS OR
    IMPLIED.  BY WAY OF EXAMPLE, BUT NOT LIMITATION, PSF MAKES NO AND
    DISCLAIMS ANY REPRESENTATION OR WARRANTY OF MERCHANTABILITY OR FITNESS
    FOR ANY PARTICULAR PURPOSE OR THAT THE USE OF PYTHON WILL NOT
    INFRINGE ANY THIRD PARTY RIGHTS.

    5. PSF SHALL NOT BE LIABLE TO LICENSEE OR ANY OTHER USERS OF PYTHON
    FOR ANY INCIDENTAL, SPECIAL, OR CONSEQUENTIAL DAMAGES OR LOSS AS
    A RESULT OF MODIFYING, DISTRIBUTING, OR OTHERWISE USING PYTHON,
    OR ANY DERIVATIVE THEREOF, EVEN IF ADVISED OF THE POSSIBILITY THEREOF.

    6. This License Agreement will automatically terminate upon a material
    breach of its terms and conditions.

    7. Nothing in this License Agreement shall be deemed to create any
    relationship of agency, partnership, or joint venture between PSF and
    Licensee.  This License Agreement does not grant permission to use PSF
    trademarks or trade name in a trademark sense to endorse or promote
    products or services of Licensee, or any third party.

    8. By copying, installing or otherwise using Python, Licensee
    agrees to be bound by the terms and conditions of this License
    Agreement.


    BEOPEN.COM LICENSE AGREEMENT FOR PYTHON 2.0
    -------------------------------------------

    BEOPEN PYTHON OPEN SOURCE LICENSE AGREEMENT VERSION 1

    1. This LICENSE AGREEMENT is between BeOpen.com ("BeOpen"), having an
    office at 160 Saratoga Avenue, Santa Clara, CA 95051, and the
    Individual or Organization ("Licensee") accessing and otherwise using
    this software in source or binary form and its associated
    documentation ("the Software").

    2. Subject to the terms and conditions of this BeOpen Python License
    Agreement, BeOpen hereby grants Licensee a non-exclusive,
    royalty-free, world-wide license to reproduce, analyze, test, perform
    and/or display publicly, prepare derivative works, distribute, and
    otherwise use the Software alone or in any derivative version,
    provided, however, that the BeOpen Python License is retained in the
    Software, alone or in any derivative version prepared by Licensee.

    3. BeOpen is making the Software available to Licensee on an "AS IS"
    basis.  BEOPEN MAKES NO REPRESENTATIONS OR WARRANTIES, EXPRESS OR
    IMPLIED.  BY WAY OF EXAMPLE, BUT NOT LIMITATION, BEOPEN MAKES NO AND
    DISCLAIMS ANY REPRESENTATION OR WARRANTY OF MERCHANTABILITY OR FITNESS
    FOR ANY PARTICULAR PURPOSE OR THAT THE USE OF THE SOFTWARE WILL NOT
    INFRINGE ANY THIRD PARTY RIGHTS.

    4. BEOPEN SHALL NOT BE LIABLE TO LICENSEE OR ANY OTHER USERS OF THE
    SOFTWARE FOR ANY INCIDENTAL, SPECIAL, OR CONSEQUENTIAL DAMAGES OR LOSS
    AS A RESULT OF USING, MODIFYING OR DISTRIBUTING THE SOFTWARE, OR ANY
    DERIVATIVE THEREOF, EVEN IF ADVISED OF THE POSSIBILITY THEREOF.

    5. This License Agreement will automatically terminate upon a material
    breach of its terms and conditions.

    6. This License Agreement shall be governed by and interpreted in all
    respects by the law of the State of California, excluding conflict of
    law provisions.  Nothing in this License Agreement shall be deemed to
    create any relationship of agency, partnership, or joint venture
    between BeOpen and Licensee.  This License Agreement does not grant
    permission to use BeOpen trademarks or trade names in a trademark
    sense to endorse or promote products or services of Licensee, or any
    third party.  As an exception, the "BeOpen Python" logos available at
    http://www.pythonlabs.com/logos.html may be used according to the
    permissions granted on that web page.

    7. By copying, installing or otherwise using the software, Licensee
    agrees to be bound by the terms and conditions of this License
    Agreement.


    CNRI LICENSE AGREEMENT FOR PYTHON 1.6.1
    ---------------------------------------

    1. This LICENSE AGREEMENT is between the Corporation for National
    Research Initiatives, having an office at 1895 Preston White Drive,
    Reston, VA 20191 ("CNRI"), and the Individual or Organization
    ("Licensee") accessing and otherwise using Python 1.6.1 software in
    source or binary form and its associated documentation.

    2. Subject to the terms and conditions of this License Agreement, CNRI
    hereby grants Licensee a nonexclusive, royalty-free, world-wide
    license to reproduce, analyze, test, perform and/or display publicly,
    prepare derivative works, distribute, and otherwise use Python 1.6.1
    alone or in any derivative version, provided, however, that CNRI's
    License Agreement and CNRI's notice of copyright, i.e., "Copyright (c)
    1995-2001 Corporation for National Research Initiatives; All Rights
    Reserved" are retained in Python 1.6.1 alone or in any derivative
    version prepared by Licensee.  Alternately, in lieu of CNRI's License
    Agreement, Licensee may substitute the following text (omitting the
    quotes): "Python 1.6.1 is made available subject to the terms and
    conditions in CNRI's License Agreement.  This Agreement together with
    Python 1.6.1 may be located on the internet using the following
    unique, persistent identifier (known as a handle): 1895.22/1013.  This
    Agreement may also be obtained from a proxy server on the internet
    using the following URL: http://hdl.handle.net/1895.22/1013".

    3. In the event Licensee prepares a derivative work that is based on
    or incorporates Python 1.6.1 or any part thereof, and wants to make
    the derivative work available to others as provided herein, then
    Licensee hereby agrees to include in any such work a brief summary of
    the changes made to Python 1.6.1.

    4. CNRI is making Python 1.6.1 available to Licensee on an "AS IS"
    basis.  CNRI MAKES NO REPRESENTATIONS OR WARRANTIES, EXPRESS OR
    IMPLIED.  BY WAY OF EXAMPLE, BUT NOT LIMITATION, CNRI MAKES NO AND
    DISCLAIMS ANY REPRESENTATION OR WARRANTY OF MERCHANTABILITY OR FITNESS
    FOR ANY PARTICULAR PURPOSE OR THAT THE USE OF PYTHON 1.6.1 WILL NOT
    INFRINGE ANY THIRD PARTY RIGHTS.

    5. CNRI SHALL NOT BE LIABLE TO LICENSEE OR ANY OTHER USERS OF PYTHON
    1.6.1 FOR ANY INCIDENTAL, SPECIAL, OR CONSEQUENTIAL DAMAGES OR LOSS AS
    A RESULT OF MODIFYING, DISTRIBUTING, OR OTHERWISE USING PYTHON 1.6.1,
    OR ANY DERIVATIVE THEREOF, EVEN IF ADVISED OF THE POSSIBILITY THEREOF.

    6. This License Agreement will automatically terminate upon a material
    breach of its terms and conditions.

    7. This License Agreement shall be governed by the federal
    intellectual property law of the United States, including without
    limitation the federal copyright law, and, to the extent such
    U.S. federal law does not apply, by the law of the Commonwealth of
    Virginia, excluding Virginia's conflict of law provisions.
    Notwithstanding the foregoing, with regard to derivative works based
    on Python 1.6.1 that incorporate non-separable material that was
    previously distributed under the GNU General Public License (GPL), the
    law of the Commonwealth of Virginia shall govern this License
    Agreement only as to issues arising under or with respect to
    Paragraphs 4, 5, and 7 of this License Agreement.  Nothing in this
    License Agreement shall be deemed to create any relationship of
    agency, partnership, or joint venture between CNRI and Licensee.  This
    License Agreement does not grant permission to use CNRI trademarks or
    trade name in a trademark sense to endorse or promote products or
    services of Licensee, or any third party.

    8. By clicking on the "ACCEPT" button where indicated, or by copying,
    installing or otherwise using Python 1.6.1, Licensee agrees to be
    bound by the terms and conditions of this License Agreement.

            ACCEPT


    CWI LICENSE AGREEMENT FOR PYTHON 0.9.0 THROUGH 1.2
    --------------------------------------------------

    Copyright (c) 1991 - 1995, Stichting Mathematisch Centrum Amsterdam,
    The Netherlands.  All rights reserved.

    Permission to use, copy, modify, and distribute this software and its
    documentation for any purpose and without fee is hereby granted,
    provided that the above copyright notice appear in all copies and that
    both that copyright notice and this permission notice appear in
    supporting documentation, and that the name of Stichting Mathematisch
    Centrum or CWI not be used in advertising or publicity pertaining to
    distribution of the software without specific, written prior
    permission.

    STICHTING MATHEMATISCH CENTRUM DISCLAIMS ALL WARRANTIES WITH REGARD TO
    THIS SOFTWARE, INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY AND
    FITNESS, IN NO EVENT SHALL STICHTING MATHEMATISCH CENTRUM BE LIABLE
    FOR ANY SPECIAL, INDIRECT OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
    WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
    ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT
    OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.

    ZERO-CLAUSE BSD LICENSE FOR CODE IN THE PYTHON DOCUMENTATION
    ----------------------------------------------------------------------

    Permission to use, copy, modify, and/or distribute this software for any
    purpose with or without fee is hereby granted.

    THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES WITH
    REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY
    AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT,
    INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM
    LOSS OF USE, DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR
    OTHER TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR
    PERFORMANCE OF THIS SOFTWARE.

#### Licenses and acknowledgements for incorporated software (CPython's `Doc/license.rst`)

    Licenses and Acknowledgements for Incorporated Software
    =======================================================

    This section is an incomplete, but growing list of licenses and acknowledgements
    for third-party software incorporated in the Python distribution.


    Mersenne Twister
    ----------------

    The :mod:`!_random` C extension underlying the :mod:`random` module
    includes code based on a download from
    http://www.math.sci.hiroshima-u.ac.jp/~m-mat/MT/MT2002/emt19937ar.html. The following are
    the verbatim comments from the original code::

       A C-program for MT19937, with initialization improved 2002/1/26.
       Coded by Takuji Nishimura and Makoto Matsumoto.

       Before using, initialize the state by using init_genrand(seed)
       or init_by_array(init_key, key_length).

       Copyright (C) 1997 - 2002, Makoto Matsumoto and Takuji Nishimura,
       All rights reserved.

       Redistribution and use in source and binary forms, with or without
       modification, are permitted provided that the following conditions
       are met:

        1. Redistributions of source code must retain the above copyright
           notice, this list of conditions and the following disclaimer.

        2. Redistributions in binary form must reproduce the above copyright
           notice, this list of conditions and the following disclaimer in the
           documentation and/or other materials provided with the distribution.

        3. The names of its contributors may not be used to endorse or promote
           products derived from this software without specific prior written
           permission.

       THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
       "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
       LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
       A PARTICULAR PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL THE COPYRIGHT OWNER OR
       CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
       EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
       PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
       PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF
       LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
       NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
       SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.


       Any feedback is very welcome.
       http://www.math.sci.hiroshima-u.ac.jp/~m-mat/MT/emt.html
       email: m-mat @ math.sci.hiroshima-u.ac.jp (remove space)


    Sockets
    -------

    The :mod:`socket` module uses the functions, :c:func:`!getaddrinfo`, and
    :c:func:`!getnameinfo`, which are coded in separate source files from the WIDE
    Project, https://www.wide.ad.jp/. ::

       Copyright (C) 1995, 1996, 1997, and 1998 WIDE Project.
       All rights reserved.

       Redistribution and use in source and binary forms, with or without
       modification, are permitted provided that the following conditions
       are met:
       1. Redistributions of source code must retain the above copyright
          notice, this list of conditions and the following disclaimer.
       2. Redistributions in binary form must reproduce the above copyright
          notice, this list of conditions and the following disclaimer in the
          documentation and/or other materials provided with the distribution.
       3. Neither the name of the project nor the names of its contributors
          may be used to endorse or promote products derived from this software
          without specific prior written permission.

       THIS SOFTWARE IS PROVIDED BY THE PROJECT AND CONTRIBUTORS "AS IS" AND
       ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
       IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
       ARE DISCLAIMED.  IN NO EVENT SHALL THE PROJECT OR CONTRIBUTORS BE LIABLE
       FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
       DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
       OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
       HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
       LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
       OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
       SUCH DAMAGE.


    Asynchronous socket services
    ----------------------------

    The :mod:`!test.support.asynchat` and :mod:`!test.support.asyncore`
    modules contain the following notice::

       Copyright 1996 by Sam Rushing

                               All Rights Reserved

       Permission to use, copy, modify, and distribute this software and
       its documentation for any purpose and without fee is hereby
       granted, provided that the above copyright notice appear in all
       copies and that both that copyright notice and this permission
       notice appear in supporting documentation, and that the name of Sam
       Rushing not be used in advertising or publicity pertaining to
       distribution of the software without specific, written prior
       permission.

       SAM RUSHING DISCLAIMS ALL WARRANTIES WITH REGARD TO THIS SOFTWARE,
       INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS, IN
       NO EVENT SHALL SAM RUSHING BE LIABLE FOR ANY SPECIAL, INDIRECT OR
       CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS
       OF USE, DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT,
       NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF OR IN
       CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.


    Cookie management
    -----------------

    The :mod:`http.cookies` module contains the following notice::

       Copyright 2000 by Timothy O'Malley <timo@alum.mit.edu>

                      All Rights Reserved

       Permission to use, copy, modify, and distribute this software
       and its documentation for any purpose and without fee is hereby
       granted, provided that the above copyright notice appear in all
       copies and that both that copyright notice and this permission
       notice appear in supporting documentation, and that the name of
       Timothy O'Malley  not be used in advertising or publicity
       pertaining to distribution of the software without specific, written
       prior permission.

       Timothy O'Malley DISCLAIMS ALL WARRANTIES WITH REGARD TO THIS
       SOFTWARE, INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY
       AND FITNESS, IN NO EVENT SHALL Timothy O'Malley BE LIABLE FOR
       ANY SPECIAL, INDIRECT OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
       WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS,
       WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS
       ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR
       PERFORMANCE OF THIS SOFTWARE.


    Execution tracing
    -----------------

    The :mod:`trace` module contains the following notice::

       portions copyright 2001, Autonomous Zones Industries, Inc., all rights...
       err...  reserved and offered to the public under the terms of the
       Python 2.2 license.
       Author: Zooko O'Whielacronx
       http://zooko.com/
       mailto:zooko@zooko.com

       Copyright 2000, Mojam Media, Inc., all rights reserved.
       Author: Skip Montanaro

       Copyright 1999, Bioreason, Inc., all rights reserved.
       Author: Andrew Dalke

       Copyright 1995-1997, Automatrix, Inc., all rights reserved.
       Author: Skip Montanaro

       Copyright 1991-1995, Stichting Mathematisch Centrum, all rights reserved.


       Permission to use, copy, modify, and distribute this Python software and
       its associated documentation for any purpose without fee is hereby
       granted, provided that the above copyright notice appears in all copies,
       and that both that copyright notice and this permission notice appear in
       supporting documentation, and that the name of neither Automatrix,
       Bioreason or Mojam Media be used in advertising or publicity pertaining to
       distribution of the software without specific, written prior permission.


    UUencode and UUdecode functions
    -------------------------------

    The ``uu`` codec contains the following notice::

       Copyright 1994 by Lance Ellinghouse
       Cathedral City, California Republic, United States of America.
                              All Rights Reserved
       Permission to use, copy, modify, and distribute this software and its
       documentation for any purpose and without fee is hereby granted,
       provided that the above copyright notice appear in all copies and that
       both that copyright notice and this permission notice appear in
       supporting documentation, and that the name of Lance Ellinghouse
       not be used in advertising or publicity pertaining to distribution
       of the software without specific, written prior permission.
       LANCE ELLINGHOUSE DISCLAIMS ALL WARRANTIES WITH REGARD TO
       THIS SOFTWARE, INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY AND
       FITNESS, IN NO EVENT SHALL LANCE ELLINGHOUSE CENTRUM BE LIABLE
       FOR ANY SPECIAL, INDIRECT OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
       WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
       ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT
       OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.

       Modified by Jack Jansen, CWI, July 1995:
       - Use binascii module to do the actual line-by-line conversion
         between ascii and binary. This results in a 1000-fold speedup. The C
         version is still 5 times faster, though.
       - Arguments more compliant with Python standard


    XML Remote Procedure Calls
    --------------------------

    The :mod:`xmlrpc.client` module contains the following notice::

           The XML-RPC client interface is

       Copyright (c) 1999-2002 by Secret Labs AB
       Copyright (c) 1999-2002 by Fredrik Lundh

       By obtaining, using, and/or copying this software and/or its
       associated documentation, you agree that you have read, understood,
       and will comply with the following terms and conditions:

       Permission to use, copy, modify, and distribute this software and
       its associated documentation for any purpose and without fee is
       hereby granted, provided that the above copyright notice appears in
       all copies, and that both that copyright notice and this permission
       notice appear in supporting documentation, and that the name of
       Secret Labs AB or the author not be used in advertising or publicity
       pertaining to distribution of the software without specific, written
       prior permission.

       SECRET LABS AB AND THE AUTHOR DISCLAIMS ALL WARRANTIES WITH REGARD
       TO THIS SOFTWARE, INCLUDING ALL IMPLIED WARRANTIES OF MERCHANT-
       ABILITY AND FITNESS.  IN NO EVENT SHALL SECRET LABS AB OR THE AUTHOR
       BE LIABLE FOR ANY SPECIAL, INDIRECT OR CONSEQUENTIAL DAMAGES OR ANY
       DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS,
       WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS
       ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE
       OF THIS SOFTWARE.


    test_epoll
    ----------

    The :mod:`!test.test_epoll` module contains the following notice::

      Copyright (c) 2001-2006 Twisted Matrix Laboratories.

      Permission is hereby granted, free of charge, to any person obtaining
      a copy of this software and associated documentation files (the
      "Software"), to deal in the Software without restriction, including
      without limitation the rights to use, copy, modify, merge, publish,
      distribute, sublicense, and/or sell copies of the Software, and to
      permit persons to whom the Software is furnished to do so, subject to
      the following conditions:

      The above copyright notice and this permission notice shall be
      included in all copies or substantial portions of the Software.

      THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
      EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
      MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
      NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE
      LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION
      OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION
      WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

    Select kqueue
    -------------

    The :mod:`select` module contains the following notice for the kqueue
    interface::

      Copyright (c) 2000 Doug White, 2006 James Knight, 2007 Christian Heimes
      All rights reserved.

      Redistribution and use in source and binary forms, with or without
      modification, are permitted provided that the following conditions
      are met:
      1. Redistributions of source code must retain the above copyright
         notice, this list of conditions and the following disclaimer.
      2. Redistributions in binary form must reproduce the above copyright
         notice, this list of conditions and the following disclaimer in the
         documentation and/or other materials provided with the distribution.

      THIS SOFTWARE IS PROVIDED BY THE AUTHOR AND CONTRIBUTORS "AS IS" AND
      ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
      IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
      ARE DISCLAIMED.  IN NO EVENT SHALL THE AUTHOR OR CONTRIBUTORS BE LIABLE
      FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
      DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
      OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
      HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
      LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
      OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
      SUCH DAMAGE.


    SipHash24
    ---------

    The file :file:`Python/pyhash.c` contains Marek Majkowski' implementation of
    Dan Bernstein's SipHash24 algorithm. It contains the following note::

      <MIT License>
      Copyright (c) 2013  Marek Majkowski <marek@popcount.org>

      Permission is hereby granted, free of charge, to any person obtaining a copy
      of this software and associated documentation files (the "Software"), to deal
      in the Software without restriction, including without limitation the rights
      to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
      copies of the Software, and to permit persons to whom the Software is
      furnished to do so, subject to the following conditions:

      The above copyright notice and this permission notice shall be included in
      all copies or substantial portions of the Software.
      </MIT License>

      Original location:
         https://github.com/majek/csiphash/

      Solution inspired by code from:
         Samuel Neves (supercop/crypto_auth/siphash24/little)
         djb (supercop/crypto_auth/siphash24/little2)
         Jean-Philippe Aumasson (https://131002.net/siphash/siphash24.c)


    strtod and dtoa
    ---------------

    The file :file:`Python/dtoa.c`, which supplies C functions dtoa and
    strtod for conversion of C doubles to and from strings, is derived
    from the file of the same name by David M. Gay, currently available
    from https://web.archive.org/web/20220517033456/http://www.netlib.org/fp/dtoa.c.
    The original file, as retrieved on March 16, 2009, contains the following
    copyright and licensing notice::

       /****************************************************************
        *
        * The author of this software is David M. Gay.
        *
        * Copyright (c) 1991, 2000, 2001 by Lucent Technologies.
        *
        * Permission to use, copy, modify, and distribute this software for any
        * purpose without fee is hereby granted, provided that this entire notice
        * is included in all copies of any software which is or includes a copy
        * or modification of this software and in all copies of the supporting
        * documentation for such software.
        *
        * THIS SOFTWARE IS BEING PROVIDED "AS IS", WITHOUT ANY EXPRESS OR IMPLIED
        * WARRANTY.  IN PARTICULAR, NEITHER THE AUTHOR NOR LUCENT MAKES ANY
        * REPRESENTATION OR WARRANTY OF ANY KIND CONCERNING THE MERCHANTABILITY
        * OF THIS SOFTWARE OR ITS FITNESS FOR ANY PARTICULAR PURPOSE.
        *
        ***************************************************************/


    OpenSSL
    -------

    The modules :mod:`hashlib`, :mod:`posix` and :mod:`ssl` use
    the OpenSSL library for added performance if made available by the
    operating system. Additionally, the Windows and macOS installers for
    Python may include a copy of the OpenSSL libraries, so we include a copy
    of the OpenSSL license here. For the OpenSSL 3.0 release,
    and later releases derived from that, the Apache License v2 applies::


                                     Apache License
                               Version 2.0, January 2004
                            https://www.apache.org/licenses/

       TERMS AND CONDITIONS FOR USE, REPRODUCTION, AND DISTRIBUTION

       1. Definitions.

          "License" shall mean the terms and conditions for use, reproduction,
          and distribution as defined by Sections 1 through 9 of this document.

          "Licensor" shall mean the copyright owner or entity authorized by
          the copyright owner that is granting the License.

          "Legal Entity" shall mean the union of the acting entity and all
          other entities that control, are controlled by, or are under common
          control with that entity. For the purposes of this definition,
          "control" means (i) the power, direct or indirect, to cause the
          direction or management of such entity, whether by contract or
          otherwise, or (ii) ownership of fifty percent (50%) or more of the
          outstanding shares, or (iii) beneficial ownership of such entity.

          "You" (or "Your") shall mean an individual or Legal Entity
          exercising permissions granted by this License.

          "Source" form shall mean the preferred form for making modifications,
          including but not limited to software source code, documentation
          source, and configuration files.

          "Object" form shall mean any form resulting from mechanical
          transformation or translation of a Source form, including but
          not limited to compiled object code, generated documentation,
          and conversions to other media types.

          "Work" shall mean the work of authorship, whether in Source or
          Object form, made available under the License, as indicated by a
          copyright notice that is included in or attached to the work
          (an example is provided in the Appendix below).

          "Derivative Works" shall mean any work, whether in Source or Object
          form, that is based on (or derived from) the Work and for which the
          editorial revisions, annotations, elaborations, or other modifications
          represent, as a whole, an original work of authorship. For the purposes
          of this License, Derivative Works shall not include works that remain
          separable from, or merely link (or bind by name) to the interfaces of,
          the Work and Derivative Works thereof.

          "Contribution" shall mean any work of authorship, including
          the original version of the Work and any modifications or additions
          to that Work or Derivative Works thereof, that is intentionally
          submitted to Licensor for inclusion in the Work by the copyright owner
          or by an individual or Legal Entity authorized to submit on behalf of
          the copyright owner. For the purposes of this definition, "submitted"
          means any form of electronic, verbal, or written communication sent
          to the Licensor or its representatives, including but not limited to
          communication on electronic mailing lists, source code control systems,
          and issue tracking systems that are managed by, or on behalf of, the
          Licensor for the purpose of discussing and improving the Work, but
          excluding communication that is conspicuously marked or otherwise
          designated in writing by the copyright owner as "Not a Contribution."

          "Contributor" shall mean Licensor and any individual or Legal Entity
          on behalf of whom a Contribution has been received by Licensor and
          subsequently incorporated within the Work.

       2. Grant of Copyright License. Subject to the terms and conditions of
          this License, each Contributor hereby grants to You a perpetual,
          worldwide, non-exclusive, no-charge, royalty-free, irrevocable
          copyright license to reproduce, prepare Derivative Works of,
          publicly display, publicly perform, sublicense, and distribute the
          Work and such Derivative Works in Source or Object form.

       3. Grant of Patent License. Subject to the terms and conditions of
          this License, each Contributor hereby grants to You a perpetual,
          worldwide, non-exclusive, no-charge, royalty-free, irrevocable
          (except as stated in this section) patent license to make, have made,
          use, offer to sell, sell, import, and otherwise transfer the Work,
          where such license applies only to those patent claims licensable
          by such Contributor that are necessarily infringed by their
          Contribution(s) alone or by combination of their Contribution(s)
          with the Work to which such Contribution(s) was submitted. If You
          institute patent litigation against any entity (including a
          cross-claim or counterclaim in a lawsuit) alleging that the Work
          or a Contribution incorporated within the Work constitutes direct
          or contributory patent infringement, then any patent licenses
          granted to You under this License for that Work shall terminate
          as of the date such litigation is filed.

       4. Redistribution. You may reproduce and distribute copies of the
          Work or Derivative Works thereof in any medium, with or without
          modifications, and in Source or Object form, provided that You
          meet the following conditions:

          (a) You must give any other recipients of the Work or
              Derivative Works a copy of this License; and

          (b) You must cause any modified files to carry prominent notices
              stating that You changed the files; and

          (c) You must retain, in the Source form of any Derivative Works
              that You distribute, all copyright, patent, trademark, and
              attribution notices from the Source form of the Work,
              excluding those notices that do not pertain to any part of
              the Derivative Works; and

          (d) If the Work includes a "NOTICE" text file as part of its
              distribution, then any Derivative Works that You distribute must
              include a readable copy of the attribution notices contained
              within such NOTICE file, excluding those notices that do not
              pertain to any part of the Derivative Works, in at least one
              of the following places: within a NOTICE text file distributed
              as part of the Derivative Works; within the Source form or
              documentation, if provided along with the Derivative Works; or,
              within a display generated by the Derivative Works, if and
              wherever such third-party notices normally appear. The contents
              of the NOTICE file are for informational purposes only and
              do not modify the License. You may add Your own attribution
              notices within Derivative Works that You distribute, alongside
              or as an addendum to the NOTICE text from the Work, provided
              that such additional attribution notices cannot be construed
              as modifying the License.

          You may add Your own copyright statement to Your modifications and
          may provide additional or different license terms and conditions
          for use, reproduction, or distribution of Your modifications, or
          for any such Derivative Works as a whole, provided Your use,
          reproduction, and distribution of the Work otherwise complies with
          the conditions stated in this License.

       5. Submission of Contributions. Unless You explicitly state otherwise,
          any Contribution intentionally submitted for inclusion in the Work
          by You to the Licensor shall be under the terms and conditions of
          this License, without any additional terms or conditions.
          Notwithstanding the above, nothing herein shall supersede or modify
          the terms of any separate license agreement you may have executed
          with Licensor regarding such Contributions.

       6. Trademarks. This License does not grant permission to use the trade
          names, trademarks, service marks, or product names of the Licensor,
          except as required for reasonable and customary use in describing the
          origin of the Work and reproducing the content of the NOTICE file.

       7. Disclaimer of Warranty. Unless required by applicable law or
          agreed to in writing, Licensor provides the Work (and each
          Contributor provides its Contributions) on an "AS IS" BASIS,
          WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or
          implied, including, without limitation, any warranties or conditions
          of TITLE, NON-INFRINGEMENT, MERCHANTABILITY, or FITNESS FOR A
          PARTICULAR PURPOSE. You are solely responsible for determining the
          appropriateness of using or redistributing the Work and assume any
          risks associated with Your exercise of permissions under this License.

       8. Limitation of Liability. In no event and under no legal theory,
          whether in tort (including negligence), contract, or otherwise,
          unless required by applicable law (such as deliberate and grossly
          negligent acts) or agreed to in writing, shall any Contributor be
          liable to You for damages, including any direct, indirect, special,
          incidental, or consequential damages of any character arising as a
          result of this License or out of the use or inability to use the
          Work (including but not limited to damages for loss of goodwill,
          work stoppage, computer failure or malfunction, or any and all
          other commercial damages or losses), even if such Contributor
          has been advised of the possibility of such damages.

       9. Accepting Warranty or Additional Liability. While redistributing
          the Work or Derivative Works thereof, You may choose to offer,
          and charge a fee for, acceptance of support, warranty, indemnity,
          or other liability obligations and/or rights consistent with this
          License. However, in accepting such obligations, You may act only
          on Your own behalf and on Your sole responsibility, not on behalf
          of any other Contributor, and only if You agree to indemnify,
          defend, and hold each Contributor harmless for any liability
          incurred by, or claims asserted against, such Contributor by reason
          of your accepting any such warranty or additional liability.

       END OF TERMS AND CONDITIONS


    expat
    -----

    The :mod:`pyexpat <xml.parsers.expat>` extension is built using an included copy of the expat
    sources unless the build is configured :option:`--with-system-expat`:

    .. literalinclude:: ../Modules/expat/COPYING
      :language: text


    libffi
    ------

    The :mod:`!_ctypes` C extension underlying the :mod:`ctypes` module
    is built using an included copy of the libffi
    sources unless the build is configured ``--with-system-libffi``::

       Copyright (c) 1996-2008  Red Hat, Inc and others.

       Permission is hereby granted, free of charge, to any person obtaining
       a copy of this software and associated documentation files (the
       "Software"), to deal in the Software without restriction, including
       without limitation the rights to use, copy, modify, merge, publish,
       distribute, sublicense, and/or sell copies of the Software, and to
       permit persons to whom the Software is furnished to do so, subject to
       the following conditions:

       The above copyright notice and this permission notice shall be included
       in all copies or substantial portions of the Software.

       THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
       EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
       MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
       NONINFRINGEMENT.  IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT
       HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY,
       WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
       OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
       DEALINGS IN THE SOFTWARE.


    zlib
    ----

    The :mod:`zlib` extension is built using an included copy of the zlib
    sources if the zlib version found on the system is too old to be
    used for the build::

      Copyright (C) 1995-2011 Jean-loup Gailly and Mark Adler

      This software is provided 'as-is', without any express or implied
      warranty.  In no event will the authors be held liable for any damages
      arising from the use of this software.

      Permission is granted to anyone to use this software for any purpose,
      including commercial applications, and to alter it and redistribute it
      freely, subject to the following restrictions:

      1. The origin of this software must not be misrepresented; you must not
         claim that you wrote the original software. If you use this software
         in a product, an acknowledgment in the product documentation would be
         appreciated but is not required.

      2. Altered source versions must be plainly marked as such, and must not be
         misrepresented as being the original software.

      3. This notice may not be removed or altered from any source distribution.

      Jean-loup Gailly        Mark Adler
      jloup@gzip.org          madler@alumni.caltech.edu


    cfuhash
    -------

    The implementation of the hash table used by the :mod:`tracemalloc` is based
    on the cfuhash project::

       Copyright (c) 2005 Don Owens
       All rights reserved.

       This code is released under the BSD license:

       Redistribution and use in source and binary forms, with or without
       modification, are permitted provided that the following conditions
       are met:

         * Redistributions of source code must retain the above copyright
           notice, this list of conditions and the following disclaimer.

         * Redistributions in binary form must reproduce the above
           copyright notice, this list of conditions and the following
           disclaimer in the documentation and/or other materials provided
           with the distribution.

         * Neither the name of the author nor the names of its
           contributors may be used to endorse or promote products derived
           from this software without specific prior written permission.

       THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
       "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
       LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS
       FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE
       COPYRIGHT OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT,
       INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
       (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
       SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
       HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT,
       STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
       ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED
       OF THE POSSIBILITY OF SUCH DAMAGE.


    libmpdec
    --------

    The :mod:`!_decimal` C extension underlying the :mod:`decimal` module
    is built using an included copy of the libmpdec
    library unless the build is configured ``--with-system-libmpdec``::

       Copyright (c) 2008-2020 Stefan Krah. All rights reserved.

       Redistribution and use in source and binary forms, with or without
       modification, are permitted provided that the following conditions
       are met:

       1. Redistributions of source code must retain the above copyright
          notice, this list of conditions and the following disclaimer.

       2. Redistributions in binary form must reproduce the above copyright
          notice, this list of conditions and the following disclaimer in the
          documentation and/or other materials provided with the distribution.

       THIS SOFTWARE IS PROVIDED BY THE AUTHOR AND CONTRIBUTORS "AS IS" AND
       ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
       IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
       ARE DISCLAIMED.  IN NO EVENT SHALL THE AUTHOR OR CONTRIBUTORS BE LIABLE
       FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
       DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
       OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
       HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
       LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
       OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
       SUCH DAMAGE.


    W3C C14N test suite
    -------------------

    The C14N 2.0 test suite in the :mod:`test` package
    (``Lib/test/xmltestdata/c14n-20/``) was retrieved from the W3C website at
    https://www.w3.org/TR/xml-c14n2-testcases/ and is distributed under the
    3-clause BSD license::

       Copyright (c) 2013 W3C(R) (MIT, ERCIM, Keio, Beihang),
       All Rights Reserved.

       Redistribution and use in source and binary forms, with or without
       modification, are permitted provided that the following conditions
       are met:

       * Redistributions of works must retain the original copyright notice,
         this list of conditions and the following disclaimer.
       * Redistributions in binary form must reproduce the original copyright
         notice, this list of conditions and the following disclaimer in the
         documentation and/or other materials provided with the distribution.
       * Neither the name of the W3C nor the names of its contributors may be
         used to endorse or promote products derived from this work without
         specific prior written permission.

       THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
       "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
       LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
       A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
       OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
       SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
       LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
       DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
       THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
       (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
       OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.


    .. _mimalloc-license:

    mimalloc
    --------

    MIT License::

       Copyright (c) 2018-2025 Microsoft Corporation, Daan Leijen

       Permission is hereby granted, free of charge, to any person obtaining a copy
       of this software and associated documentation files (the "Software"), to deal
       in the Software without restriction, including without limitation the rights
       to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
       copies of the Software, and to permit persons to whom the Software is
       furnished to do so, subject to the following conditions:

       The above copyright notice and this permission notice shall be included in all
       copies or substantial portions of the Software.

       THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
       IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
       FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
       AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
       LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
       OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
       SOFTWARE.


    asyncio
    ----------

    Parts of the :mod:`asyncio` module are incorporated from
    `uvloop 0.16 <https://github.com/MagicStack/uvloop/tree/v0.16.0>`_,
    which is distributed under the MIT license::

      Copyright (c) 2015-2021 MagicStack Inc.  http://magic.io

      Permission is hereby granted, free of charge, to any person obtaining
      a copy of this software and associated documentation files (the
      "Software"), to deal in the Software without restriction, including
      without limitation the rights to use, copy, modify, merge, publish,
      distribute, sublicense, and/or sell copies of the Software, and to
      permit persons to whom the Software is furnished to do so, subject to
      the following conditions:

      The above copyright notice and this permission notice shall be
      included in all copies or substantial portions of the Software.

      THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
      EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
      MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
      NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE
      LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION
      OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION
      WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.


    Global Unbounded Sequences (GUS)
    --------------------------------

    The file :file:`Python/qsbr.c` is adapted from FreeBSD's "Global Unbounded
    Sequences" safe memory reclamation scheme in
    `subr_smr.c <https://github.com/freebsd/freebsd-src/blob/main/sys/kern/subr_smr.c>`_.
    The file is distributed under the 2-Clause BSD License::

      Copyright (c) 2019,2020 Jeffrey Roberson <jeff@FreeBSD.org>

      Redistribution and use in source and binary forms, with or without
      modification, are permitted provided that the following conditions
      are met:
      1. Redistributions of source code must retain the above copyright
         notice unmodified, this list of conditions, and the following
         disclaimer.
      2. Redistributions in binary form must reproduce the above copyright
         notice, this list of conditions and the following disclaimer in the
         documentation and/or other materials provided with the distribution.

      THIS SOFTWARE IS PROVIDED BY THE AUTHOR "AS IS" AND ANY EXPRESS OR
      IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
      OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
      IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT,
      INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
      NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
      DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
      THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
      (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
      THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.


    Zstandard bindings
    ------------------

    Zstandard bindings in :file:`Modules/_zstd` and :file:`Lib/compression/zstd`
    are based on code from the
    `pyzstd library <https://github.com/Rogdham/pyzstd/>`_, copyright Ma Lin and
    contributors. The pyzstd code is distributed under the 3-Clause BSD License::

      Copyright (c) 2020-present, Ma Lin and contributors.
      All rights reserved.

      Redistribution and use in source and binary forms, with or without
      modification, are permitted provided that the following conditions are met:

      1. Redistributions of source code must retain the above copyright notice, this
         list of conditions and the following disclaimer.

      2. Redistributions in binary form must reproduce the above copyright notice,
         this list of conditions and the following disclaimer in the documentation
         and/or other materials provided with the distribution.

      3. Neither the name of the copyright holder nor the names of its
         contributors may be used to endorse or promote products derived from
         this software without specific prior written permission.

      THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
      AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
      IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
      DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
      FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
      DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
      SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
      CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
      OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
      OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.


    Profiling module
    ----------------

    The :mod:`!profiling` module includes vendored third-party libraries in
    :file:`Lib/profiling/sampling/_vendor/` with the following licenses:

    **d3-flamegraph**

    The d3-flamegraph library is distributed under the Apache License, Version 2.0.
    See the OpenSSL section above for the full text of the Apache License Version 2.0.

    **d3.js**

    The d3.js library contains the following notice::

      Copyright 2010-2021 Mike Bostock

      Permission to use, copy, modify, and/or distribute this software for any purpose
      with or without fee is hereby granted, provided that the above copyright notice
      and this permission notice appear in all copies.

      THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES WITH
      REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY AND
      FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT,
      INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS
      OF USE, DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER
      TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF
      THIS SOFTWARE.


    Pixi packages
    -------------

    The Pixi package definitions found in :file:`Tools/pixi-packages` are derived
    from https://github.com/conda-forge/python-feedstock which contains the following
    license::

      BSD-3-Clause license
      Copyright (c) 2015-2026, conda-forge contributors
      All rights reserved.

      Redistribution and use in source and binary forms, with or without
      modification, are permitted provided that the following conditions are met:

        1. Redistributions of source code must retain the above copyright notice,
           this list of conditions and the following disclaimer.
        2. Redistributions in binary form must reproduce the above copyright
           notice, this list of conditions and the following disclaimer in the
           documentation and/or other materials provided with the distribution.
        3. Neither the name of the copyright holder nor the names of its
           contributors may be used to endorse or promote products derived from
           this software without specific prior written permission.

      THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
      AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
      IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
      ARE DISCLAIMED. IN NO EVENT SHALL THE REGENTS OR CONTRIBUTORS BE LIABLE FOR
      ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
      DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
      SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
      CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
      LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
      OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH
      DAMAGE.


    Unicode Character Database
    --------------------------

    An extract of the `Unicode Character Database <https://www.unicode.org/ucd/>`__,
    converted to an internal format, is used by the :mod:`unicodedata` module and
    for the Unicode support of the :class:`str` type. The original Unicode data
    files are distributed under the `Unicode License <https://www.unicode.org/license.txt>`__::

      UNICODE LICENSE V3

      COPYRIGHT AND PERMISSION NOTICE

      Copyright © 1991-2026 Unicode, Inc.

      NOTICE TO USER: Carefully read the following legal agreement. BY
      DOWNLOADING, INSTALLING, COPYING OR OTHERWISE USING DATA FILES, AND/OR
      SOFTWARE, YOU UNEQUIVOCALLY ACCEPT, AND AGREE TO BE BOUND BY, ALL OF THE
      TERMS AND CONDITIONS OF THIS AGREEMENT. IF YOU DO NOT AGREE, DO NOT
      DOWNLOAD, INSTALL, COPY, DISTRIBUTE OR USE THE DATA FILES OR SOFTWARE.

      Permission is hereby granted, free of charge, to any person obtaining a
      copy of data files and any associated documentation (the "Data Files") or
      software and any associated documentation (the "Software") to deal in the
      Data Files or Software without restriction, including without limitation
      the rights to use, copy, modify, merge, publish, distribute, and/or sell
      copies of the Data Files or Software, and to permit persons to whom the
      Data Files or Software are furnished to do so, provided that either (a)
      this copyright and permission notice appear with all copies of the Data
      Files or Software, or (b) this copyright and permission notice appear in
      associated Documentation.

      THE DATA FILES AND SOFTWARE ARE PROVIDED "AS IS", WITHOUT WARRANTY OF ANY
      KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
      MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT OF
      THIRD PARTY RIGHTS.

      IN NO EVENT SHALL THE COPYRIGHT HOLDER OR HOLDERS INCLUDED IN THIS NOTICE
      BE LIABLE FOR ANY CLAIM, OR ANY SPECIAL INDIRECT OR CONSEQUENTIAL DAMAGES,
      OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS,
      WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION,
      ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THE DATA
      FILES OR SOFTWARE.

      Except as contained in this notice, the name of a copyright holder shall
      not be used in advertising or otherwise to promote the sale, use or other
      dealings in these Data Files or Software without prior written
      authorization of the copyright holder.

#### HACL\* (CPython's `Modules/_hacl`)

    /* MIT License
     *
     * Copyright (c) 2016-2022 INRIA, CMU and Microsoft Corporation
     * Copyright (c) 2022-2023 HACL* Contributors
     *
     * Permission is hereby granted, free of charge, to any person obtaining a copy
     * of this software and associated documentation files (the "Software"), to deal
     * in the Software without restriction, including without limitation the rights
     * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
     * copies of the Software, and to permit persons to whom the Software is
     * furnished to do so, subject to the following conditions:
     *
     * The above copyright notice and this permission notice shall be included in all
     * copies or substantial portions of the Software.
     *
     * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
     * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
     * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
     * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
     * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
     * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
     * SOFTWARE.
     */

<a id="cpython-windows"></a>
### python.org's Windows build of CPython

The Windows package holds python.org's embeddable CPython 3.15.3 for amd64 (checksum-pinned in
`tools/fetch_windows_python.sh`): `python315.dll`, `python3.dll`, and the extension modules
and DLLs in `lib/Python/DLLs/`. Its notice is python.org's `LICENSE.txt` from that archive,
shipped unchanged as `PYTHON-LICENSE.txt` at the package root. It holds the Python license and
the terms for the Microsoft Distributable Code the build links, and the licenses of the
libraries the build bundles: bzip2, libffi, OpenSSL (Apache-2.0), Zstandard, and others it
names.

<a id="msvc-runtime"></a>
### Microsoft Visual C++ runtime

`vcruntime140.dll` and `vcruntime140_1.dll` come with python.org's Windows build, which needs
them. They are Microsoft Distributable Code, redistributed under the conditions stated in
`PYTHON-LICENSE.txt` ("Additional Conditions for this Windows binary build").

<a id="openssl"></a>
### OpenSSL

`libssl-3.dll` and `libcrypto-3.dll` (OpenSSL 3.5.10, https://www.openssl.org) come with
python.org's Windows build, for the `ssl` and `hashlib` modules. OpenSSL 3 is under the Apache
License 2.0; the full text is in `PYTHON-LICENSE.txt`.

<a id="libffi"></a>
### libffi

libffi (https://github.com/libffi/libffi) backs Python's `ctypes`. On Windows `libffi-8.dll`
(libffi 3.4.4, the version python.org's build of CPython 3.15.3 fetches in
`PCbuild/get_externals.bat`) comes with python.org's build; its notice is also in
`PYTHON-LICENSE.txt`. The web build links libffi 3.4.6, built by CPython's
`Platforms/emscripten` tooling. Linux uses the host's libffi.

    libffi - Copyright (c) 1996-2024  Anthony Green, Red Hat, Inc and others.
    See source files for details.

    Permission is hereby granted, free of charge, to any person obtaining
    a copy of this software and associated documentation files (the
    ``Software''), to deal in the Software without restriction, including
    without limitation the rights to use, copy, modify, merge, publish,
    distribute, sublicense, and/or sell copies of the Software, and to
    permit persons to whom the Software is furnished to do so, subject to
    the following conditions:

    The above copyright notice and this permission notice shall be
    included in all copies or substantial portions of the Software.

    THE SOFTWARE IS PROVIDED ``AS IS'', WITHOUT WARRANTY OF ANY KIND,
    EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
    MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
    IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
    CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
    TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
    SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

<a id="sqlite"></a>
### SQLite

SQLite (https://sqlite.org) is in the public domain. On Windows `sqlite3.dll` (SQLite 3.53.4)
comes with python.org's build, for the `sqlite3` module; the web build links Emscripten's
SQLite port (3.39.0). Linux uses the host's SQLite.

<a id="expat"></a>
### Expat

Expat (https://libexpat.github.io) 2.11.0, the copy CPython 3.15.3 bundles in
`Modules/expat`, is compiled into the `pyexpat` extension module on every platform (python.org's
`pyexpat.pyd` on Windows is built from the same copy). CPython's own notice list above names
it but does not reproduce its text; it is Expat's `COPYING`:

    Copyright (c) 1998-2000 Thai Open Source Software Center Ltd and Clark Cooper
    Copyright (c) 2001-2025 Expat maintainers

    Permission is hereby granted, free of charge, to any person obtaining
    a copy of this software and associated documentation files (the
    "Software"), to deal in the Software without restriction, including
    without limitation the rights to use, copy, modify, merge, publish,
    distribute, sublicense, and/or sell copies of the Software, and to
    permit persons to whom the Software is furnished to do so, subject to
    the following conditions:

    The above copyright notice and this permission notice shall be included
    in all copies or substantial portions of the Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
    EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
    MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
    IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
    CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
    TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
    SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

<a id="mpdecimal"></a>
### mpdecimal

libmpdec, from mpdecimal (https://www.bytereef.org/mpdecimal/), is compiled into the `_decimal`
extension module. Linux: libmpdec 2.5.1, the copy CPython bundles in `Modules/_decimal/libmpdec`
(its notice is in CPython's list above). Windows: mpdecimal 4.0.0, in python.org's
`_decimal.pyd`. Web: mpdecimal 4.0.1, built by CPython's `Platforms/emscripten` tooling. The
4.0 releases' notice:

    Copyright (c) 2008-2025 Stefan Krah. All rights reserved.

    Redistribution and use in source and binary forms, with or without
    modification, are permitted provided that the following conditions
    are met:

    1. Redistributions of source code must retain the above copyright
       notice, this list of conditions and the following disclaimer.
    2. Redistributions in binary form must reproduce the above copyright
       notice, this list of conditions and the following disclaimer in the
       documentation and/or other materials provided with the distribution.

    THIS SOFTWARE IS PROVIDED BY THE AUTHOR AND CONTRIBUTORS ``AS IS'' AND
    ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
    IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
    ARE DISCLAIMED.  IN NO EVENT SHALL THE AUTHOR OR CONTRIBUTORS BE LIABLE
    FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
    DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
    OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
    HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
    LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
    OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
    SUCH DAMAGE.

<a id="xz"></a>
### XZ Utils (liblzma)

liblzma from XZ Utils 5.8.1 (https://tukaani.org/xz/) is compiled into python.org's
`_lzma.pyd`, for the `lzma` module. liblzma is under the BSD Zero Clause License:

    Permission to use, copy, modify, and/or distribute this
    software for any purpose with or without fee is hereby granted.

    THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL
    WARRANTIES WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED
    WARRANTIES OF MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL
    THE AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT, INDIRECT, OR
    CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM
    LOSS OF USE, DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT,
    NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF OR IN
    CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.

<a id="zstd"></a>
### Zstandard

Zstandard 1.6.0 (https://facebook.github.io/zstd/) is compiled into python.org's `_zstd.pyd`,
for the `compression.zstd` module. It is under the BSD license whose text is in
`PYTHON-LICENSE.txt` ("BSD License For Zstandard software").

<a id="sfml-port"></a>
### Engine code ported from SFML

* McRogueFace's engine (every platform, the web build included) contains code ported from SFML
  2.6.2 (https://www.sfml-dev.org): the shape tessellation and transforms in
  `src/render/Geometry.h`/`.cpp` (from `sf::Shape`, `sf::RectangleShape`, `sf::CircleShape`,
  `sf::ConvexShape`, `sf::Transformable`), and the text engine in `src/render/text/` (from
  `sf::Font` and `sf::Text`: glyph rasterisation, glyph page packing, text layout and bounds).
* These are altered versions of SFML's source, marked as such in each file's header comment
  ("ported from SFML 2.6"); they are not the original software. SFML's notice:

    SFML - Copyright (C) 2007-2023 Laurent Gomila - laurent@sfml-dev.org

    This software is provided 'as-is', without any express or implied warranty. In no event will the authors be held liable for any damages arising from the use of this software.

    Permission is granted to anyone to use this software for any purpose, including commercial applications, and to alter it and redistribute it freely, subject to the following restrictions:

      1. The origin of this software must not be misrepresented; you must not claim that you wrote the original software.  If you use this software in a product, an acknowledgment in the product documentation would be appreciated but is not required.
      2. Altered source versions must be plainly marked as such, and must not be misrepresented as being the original software.
      3. This notice may not be removed or altered from any source distribution.

<a id="freetype"></a>
### FreeType

* Windows: version 2.14.3 (https://freetype.org), built from the `modules/freetype` submodule
  and linked statically into `mcrogueface.exe`. Web: version 2.13.3,
  the FreeType port of Emscripten 5.0.0 (`-sUSE_FREETYPE`), which Emscripten pins. Linux uses
  the host's FreeType.
* Portions of this software are copyright © 2026 The FreeType Project (https://freetype.org)
  (Windows, 2.14.3) and copyright © 2024 The FreeType Project (www.freetype.org) (web, 2.13.3).
  All rights reserved.
* FreeType is offered under the FreeType License or the GPL version 2; McRogueFace takes it
  under the FreeType License, below. Its BDF and PCF drivers are under the X11-style licenses
  that follow it, its gzip module under the zlib license (see `zlib`), and code in its
  autofitter taken from HarfBuzz under the 'Old MIT' license.

                        The FreeType Project LICENSE
                        ----------------------------

                                2006-Jan-27

                        Copyright 1996-2002, 2006 by
              David Turner, Robert Wilhelm, and Werner Lemberg



    Introduction
    ============

      The FreeType  Project is distributed in  several archive packages;
      some of them may contain, in addition to the FreeType font engine,
      various tools and  contributions which rely on, or  relate to, the
      FreeType Project.

      This  license applies  to all  files found  in such  packages, and
      which do not  fall under their own explicit  license.  The license
      affects  thus  the  FreeType   font  engine,  the  test  programs,
      documentation and makefiles, at the very least.

      This  license   was  inspired  by  the  BSD,   Artistic,  and  IJG
      (Independent JPEG  Group) licenses, which  all encourage inclusion
      and  use of  free  software in  commercial  and freeware  products
      alike.  As a consequence, its main points are that:

        o We don't promise that this software works. However, we will be
          interested in any kind of bug reports. (`as is' distribution)

        o You can  use this software for whatever you  want, in parts or
          full form, without having to pay us. (`royalty-free' usage)

        o You may not pretend that  you wrote this software.  If you use
          it, or  only parts of it,  in a program,  you must acknowledge
          somewhere  in  your  documentation  that  you  have  used  the
          FreeType code. (`credits')

      We  specifically  permit  and  encourage  the  inclusion  of  this
      software, with  or without modifications,  in commercial products.
      We  disclaim  all warranties  covering  The  FreeType Project  and
      assume no liability related to The FreeType Project.


      Finally,  many  people  asked  us  for  a  preferred  form  for  a
      credit/disclaimer to use in compliance with this license.  We thus
      encourage you to use the following text:

       """
        Portions of this software are copyright © <year> The FreeType
        Project (https://freetype.org).  All rights reserved.
       """

      Please replace <year> with the value from the FreeType version you
      actually use.


    Legal Terms
    ===========

    0. Definitions
    --------------

      Throughout this license,  the terms `package', `FreeType Project',
      and  `FreeType  archive' refer  to  the  set  of files  originally
      distributed  by the  authors  (David Turner,  Robert Wilhelm,  and
      Werner Lemberg) as the `FreeType Project', be they named as alpha,
      beta or final release.

      `You' refers to  the licensee, or person using  the project, where
      `using' is a generic term including compiling the project's source
      code as  well as linking it  to form a  `program' or `executable'.
      This  program is  referred to  as  `a program  using the  FreeType
      engine'.

      This  license applies  to all  files distributed  in  the original
      FreeType  Project,   including  all  source   code,  binaries  and
      documentation,  unless  otherwise  stated   in  the  file  in  its
      original, unmodified form as  distributed in the original archive.
      If you are  unsure whether or not a particular  file is covered by
      this license, you must contact us to verify this.

      The FreeType  Project is copyright (C) 1996-2000  by David Turner,
      Robert Wilhelm, and Werner Lemberg.  All rights reserved except as
      specified below.

    1. No Warranty
    --------------

      THE FREETYPE PROJECT  IS PROVIDED `AS IS' WITHOUT  WARRANTY OF ANY
      KIND, EITHER  EXPRESS OR IMPLIED,  INCLUDING, BUT NOT  LIMITED TO,
      WARRANTIES  OF  MERCHANTABILITY   AND  FITNESS  FOR  A  PARTICULAR
      PURPOSE.  IN NO EVENT WILL ANY OF THE AUTHORS OR COPYRIGHT HOLDERS
      BE LIABLE  FOR ANY DAMAGES CAUSED  BY THE USE OR  THE INABILITY TO
      USE, OF THE FREETYPE PROJECT.

    2. Redistribution
    -----------------

      This  license  grants  a  worldwide, royalty-free,  perpetual  and
      irrevocable right  and license to use,  execute, perform, compile,
      display,  copy,   create  derivative  works   of,  distribute  and
      sublicense the  FreeType Project (in  both source and  object code
      forms)  and  derivative works  thereof  for  any  purpose; and  to
      authorize others  to exercise  some or all  of the  rights granted
      herein, subject to the following conditions:

        o Redistribution of  source code  must retain this  license file
          (`FTL.TXT') unaltered; any  additions, deletions or changes to
          the original  files must be clearly  indicated in accompanying
          documentation.   The  copyright   notices  of  the  unaltered,
          original  files must  be  preserved in  all  copies of  source
          files.

        o Redistribution in binary form must provide a  disclaimer  that
          states  that  the software is based in part of the work of the
          FreeType Team,  in  the  distribution  documentation.  We also
          encourage you to put an URL to the FreeType web page  in  your
          documentation, though this isn't mandatory.

      These conditions  apply to any  software derived from or  based on
      the FreeType Project,  not just the unmodified files.   If you use
      our work, you  must acknowledge us.  However, no  fee need be paid
      to us.

    3. Advertising
    --------------

      Neither the  FreeType authors and  contributors nor you  shall use
      the name of the  other for commercial, advertising, or promotional
      purposes without specific prior written permission.

      We suggest,  but do not require, that  you use one or  more of the
      following phrases to refer  to this software in your documentation
      or advertising  materials: `FreeType Project',  `FreeType Engine',
      `FreeType library', or `FreeType Distribution'.

      As  you have  not signed  this license,  you are  not  required to
      accept  it.   However,  as  the FreeType  Project  is  copyrighted
      material, only  this license, or  another one contracted  with the
      authors, grants you  the right to use, distribute,  and modify it.
      Therefore,  by  using,  distributing,  or modifying  the  FreeType
      Project, you indicate that you understand and accept all the terms
      of this license.

    4. Contacts
    -----------

      There are two mailing lists related to FreeType:

        o freetype@nongnu.org

          Discusses general use and applications of FreeType, as well as
          future and  wanted additions to the  library and distribution.
          If  you are looking  for support,  start in  this list  if you
          haven't found anything to help you in the documentation.

        o freetype-devel@nongnu.org

          Discusses bugs,  as well  as engine internals,  design issues,
          specific licenses, porting, etc.

      Our home page can be found at

        https://freetype.org


    --- end of FTL.TXT ---

#### FreeType's BDF driver

    License
    *******

    Copyright (C) 2001-2002 by Francesco Zappa Nardelli

    Permission is hereby granted, free of charge, to any person obtaining
    a copy of this software and associated documentation files (the
    "Software"), to deal in the Software without restriction, including
    without limitation the rights to use, copy, modify, merge, publish,
    distribute, sublicense, and/or sell copies of the Software, and to
    permit persons to whom the Software is furnished to do so, subject to
    the following conditions:

    The above copyright notice and this permission notice shall be
    included in all copies or substantial portions of the Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
    EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
    MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
    IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
    CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
    TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
    SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

    *** Portions of the driver (that is, bdflib.c and bdf.h):

    Copyright 2000 Computing Research Labs, New Mexico State University
    Copyright 2001-2002, 2011 Francesco Zappa Nardelli

    Permission is hereby granted, free of charge, to any person obtaining a
    copy of this software and associated documentation files (the "Software"),
    to deal in the Software without restriction, including without limitation
    the rights to use, copy, modify, merge, publish, distribute, sublicense,
    and/or sell copies of the Software, and to permit persons to whom the
    Software is furnished to do so, subject to the following conditions:

    The above copyright notice and this permission notice shall be included in
    all copies or substantial portions of the Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
    IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
    FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
    THE COMPUTING RESEARCH LAB OR NEW MEXICO STATE UNIVERSITY BE LIABLE FOR ANY
    CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT
    OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR
    THE USE OR OTHER DEALINGS IN THE SOFTWARE.

#### FreeType's PCF driver

    License
    *******

    Copyright (C) 2000 by Francesco Zappa Nardelli

    Permission is hereby granted, free of charge, to any person obtaining
    a copy of this software and associated documentation files (the
    "Software"), to deal in the Software without restriction, including
    without limitation the rights to use, copy, modify, merge, publish,
    distribute, sublicense, and/or sell copies of the Software, and to
    permit persons to whom the Software is furnished to do so, subject to
    the following conditions:

    The above copyright notice and this permission notice shall be
    included in all copies or substantial portions of the Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
    EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
    MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
    IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
    CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
    TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
    SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

<a id="libtcod"></a>
### libtcod

* libtcod 2.2.2 plus the commits of the fork https://github.com/jmccardle/libtcod-headless,
  built from the `modules/libtcod-headless` submodule (no SDL). Upstream:
  https://github.com/libtcod/libtcod.
* Linux and Windows: LodePNG, utf8proc and stb_truetype are compiled into the library from
  its `src/vendor/` copies, and on Windows it loads `libz.dll` (`zlib`). Web: LodePNG,
  utf8proc and stb are the commits its CMake build fetches.

    BSD 3-Clause License

    Copyright © 2008-2026, Jice and the libtcod contributors.
    All rights reserved.

    Redistribution and use in source and binary forms, with or without
    modification, are permitted provided that the following conditions are met:

    1. Redistributions of source code must retain the above copyright notice,
       this list of conditions and the following disclaimer.

    2. Redistributions in binary form must reproduce the above copyright notice,
       this list of conditions and the following disclaimer in the documentation
       and/or other materials provided with the distribution.

    3. Neither the name of the copyright holder nor the names of its
       contributors may be used to endorse or promote products derived from
       this software without specific prior written permission.

    THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
    AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
    IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
    ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
    LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
    CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
    SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
    INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
    CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
    ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
    POSSIBILITY OF SUCH DAMAGE.

<a id="lodepng"></a>
### LodePNG

https://github.com/lvandeve/lodepng, compiled into libtcod.

    LodePNG version 20180611

    Copyright (c) 2005-2018 Lode Vandevenne

    This software is provided 'as-is', without any express or implied
    warranty. In no event will the authors be held liable for any damages
    arising from the use of this software.

    Permission is granted to anyone to use this software for any purpose,
    including commercial applications, and to alter it and redistribute it
    freely, subject to the following restrictions:

        1. The origin of this software must not be misrepresented; you must not
        claim that you wrote the original software. If you use this software
        in a product, an acknowledgment in the product documentation would be
        appreciated but is not required.

        2. Altered source versions must be plainly marked as such, and must not be
        misrepresented as being the original software.

        3. This notice may not be removed or altered from any source
        distribution.

<a id="utf8proc"></a>
### utf8proc

utf8proc 2.11.3 (https://github.com/JuliaStrings/utf8proc), compiled into libtcod. Its license
file, which also covers the Unicode data compiled into it:

    ## utf8proc license ##

    **utf8proc** is a software package originally developed
    by Jan Behrens and the rest of the Public Software Group, who
    deserve nearly all of the credit for this library, that is now maintained by the Julia-language developers.  Like the original utf8proc,
    whose copyright and license statements are reproduced below, all new
    work on the utf8proc library is licensed under the [MIT "expat"
    license](http://opensource.org/licenses/MIT):

    *Copyright &copy; 2014-2021 by Steven G. Johnson, Jiahao Chen, Tony Kelman, Jonas Fonseca, and other contributors listed in the git history.*

    Permission is hereby granted, free of charge, to any person obtaining a
    copy of this software and associated documentation files (the "Software"),
    to deal in the Software without restriction, including without limitation
    the rights to use, copy, modify, merge, publish, distribute, sublicense,
    and/or sell copies of the Software, and to permit persons to whom the
    Software is furnished to do so, subject to the following conditions:

    The above copyright notice and this permission notice shall be included in
    all copies or substantial portions of the Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
    IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
    FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
    AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
    LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
    FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
    DEALINGS IN THE SOFTWARE.

    ## Original utf8proc license ##

    *Copyright (c) 2009, 2013 Public Software Group e. V., Berlin, Germany*

    Permission is hereby granted, free of charge, to any person obtaining a
    copy of this software and associated documentation files (the "Software"),
    to deal in the Software without restriction, including without limitation
    the rights to use, copy, modify, merge, publish, distribute, sublicense,
    and/or sell copies of the Software, and to permit persons to whom the
    Software is furnished to do so, subject to the following conditions:

    The above copyright notice and this permission notice shall be included in
    all copies or substantial portions of the Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
    IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
    FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
    AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
    LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
    FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
    DEALINGS IN THE SOFTWARE.

    ## Unicode data license ##

    This software contains data (`utf8proc_data.c`) derived from processing
    the Unicode data files. The following license applies to that data:

    **COPYRIGHT AND PERMISSION NOTICE**

    *Copyright (c) 1991-2007 Unicode, Inc. All rights reserved. Distributed
    under the Terms of Use in http://www.unicode.org/copyright.html.*

    Permission is hereby granted, free of charge, to any person obtaining a
    copy of the Unicode data files and any associated documentation (the "Data
    Files") or Unicode software and any associated documentation (the
    "Software") to deal in the Data Files or Software without restriction,
    including without limitation the rights to use, copy, modify, merge,
    publish, distribute, and/or sell copies of the Data Files or Software, and
    to permit persons to whom the Data Files or Software are furnished to do
    so, provided that (a) the above copyright notice(s) and this permission
    notice appear with all copies of the Data Files or Software, (b) both the
    above copyright notice(s) and this permission notice appear in associated
    documentation, and (c) there is clear notice in each modified Data File or
    in the Software as well as in the documentation associated with the Data
    File(s) or Software that the data or software has been modified.

    THE DATA FILES AND SOFTWARE ARE PROVIDED "AS IS", WITHOUT WARRANTY OF ANY
    KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
    MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT OF
    THIRD PARTY RIGHTS. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR HOLDERS
    INCLUDED IN THIS NOTICE BE LIABLE FOR ANY CLAIM, OR ANY SPECIAL INDIRECT OR
    CONSEQUENTIAL DAMAGES, OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF
    USE, DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER
    TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR
    PERFORMANCE OF THE DATA FILES OR SOFTWARE.

    Except as contained in this notice, the name of a copyright holder shall
    not be used in advertising or otherwise to promote the sale, use or other
    dealings in these Data Files or Software without prior written
    authorization of the copyright holder.

    Unicode and the Unicode logo are trademarks of Unicode, Inc., and may be
    registered in some jurisdictions. All other trademarks and registered
    trademarks mentioned herein are the property of their respective owners.

<a id="stb"></a>
### stb

Sean Barrett's single-file libraries (https://github.com/nothings/stb): stb_image 2.28 and
stb_image_write 1.16 in the engine (`src/render/stb`, the copies SFML 2.6 vendored), on every
platform, stb_truetype in libtcod (1.20, its vendored
copy, on Linux and Windows; the web build links none of libtcod's stb_truetype code). Each is
offered under the choice of licenses below; McRogueFace takes them as public domain.

    This software is available under 2 licenses -- choose whichever you prefer.
    ------------------------------------------------------------------------------
    ALTERNATIVE A - MIT License
    Copyright (c) 2017 Sean Barrett
    Permission is hereby granted, free of charge, to any person obtaining a copy of
    this software and associated documentation files (the "Software"), to deal in
    the Software without restriction, including without limitation the rights to
    use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies
    of the Software, and to permit persons to whom the Software is furnished to do
    so, subject to the following conditions:
    The above copyright notice and this permission notice shall be included in all
    copies or substantial portions of the Software.
    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
    IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
    FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
    AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
    LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
    OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
    SOFTWARE.
    ------------------------------------------------------------------------------
    ALTERNATIVE B - Public Domain (www.unlicense.org)
    This is free and unencumbered software released into the public domain.
    Anyone is free to copy, modify, publish, use, compile, sell, or distribute this
    software, either in source code form or as a compiled binary, for any purpose,
    commercial or non-commercial, and by any means.
    In jurisdictions that recognize copyright laws, the author or authors of this
    software dedicate any and all copyright interest in the software to the public
    domain. We make this dedication for the benefit of the public at large and to
    the detriment of our heirs and successors. We intend this dedication to be an
    overt act of relinquishment in perpetuity of all present and future rights to
    this software under copyright law.
    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
    IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
    FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
    AUTHORS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN
    ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION
    WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

<a id="zlib"></a>
### zlib

https://zlib.net. Windows: `libz.dll`, built from libtcod's pinned copy (zlib 1.3.1.2) for
libtcod, and zlib-ng 2.2.5 (https://github.com/zlib-ng/zlib-ng), compiled into python.org's
`python315.dll` for Python's `zlib` module; zlib-ng's notice is zlib's, with the copyright line
"(C) 1995-2024 Jean-loup Gailly and Mark Adler". Web: the Emscripten port, zlib 1.3.1, for
Python's `zlib` module. FreeType's gzip module is under the same license.

    Copyright notice:

     (C) 1995-2025 Jean-loup Gailly and Mark Adler

      This software is provided 'as-is', without any express or implied
      warranty.  In no event will the authors be held liable for any damages
      arising from the use of this software.

      Permission is granted to anyone to use this software for any purpose,
      including commercial applications, and to alter it and redistribute it
      freely, subject to the following restrictions:

      1. The origin of this software must not be misrepresented; you must not
         claim that you wrote the original software. If you use this software
         in a product, an acknowledgment in the product documentation would be
         appreciated but is not required.
      2. Altered source versions must be plainly marked as such, and must not be
         misrepresented as being the original software.
      3. This notice may not be removed or altered from any source distribution.

      Jean-loup Gailly        Mark Adler
      jloup@gzip.org          madler@alumni.caltech.edu

<a id="nlohmann-json"></a>
### JSON for Modern C++

Version 3.12.0 (https://github.com/nlohmann/json), the `modules/json` submodule, compiled into
the engine (LDtk and Tiled import). Parts of it are copyright 2008-2009 Björn Hoehrmann (UTF-8
decoder), 2009 Florian Loitsch (Grisu2), 2018 The Abseil Authors and 2016-2021 Evan Nemerson
(Hedley, CC0-1.0), under the same MIT license.

    MIT License

    Copyright (c) 2013-2026 Niels Lohmann

    Permission is hereby granted, free of charge, to any person obtaining a copy
    of this software and associated documentation files (the "Software"), to deal
    in the Software without restriction, including without limitation the rights
    to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
    copies of the Software, and to permit persons to whom the Software is
    furnished to do so, subject to the following conditions:

    The above copyright notice and this permission notice shall be included in all
    copies or substantial portions of the Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
    IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
    FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
    AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
    LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
    OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
    SOFTWARE.

<a id="rapidxml"></a>
### RapidXML

Version 1.17 of https://github.com/Fe-Bell/RapidXML (based on Marcin Kalicinski's RapidXML),
the `modules/RapidXML` submodule, compiled into the engine (Tiled import). It is offered under
the Boost Software License or the MIT license; both are reproduced from its license file:

    Use of this software is granted under one of the following two licenses,
    to be chosen freely by the user.

    1. Boost Software License - Version 1.0 - August 17th, 2003
    ===============================================================================

    Copyright (c) 2006, 2007 Marcin Kalicinski

    Permission is hereby granted, free of charge, to any person or organization
    obtaining a copy of the software and accompanying documentation covered by
    this license (the "Software") to use, reproduce, display, distribute,
    execute, and transmit the Software, and to prepare derivative works of the
    Software, and to permit third-parties to whom the Software is furnished to
    do so, all subject to the following:

    The copyright notices in the Software and this entire statement, including
    the above license grant, this restriction and the following disclaimer,
    must be included in all copies of the Software, in whole or in part, and
    all derivative works of the Software, unless such copies or derivative
    works are solely in the form of machine-executable object code generated by
    a source language processor.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
    IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
    FITNESS FOR A PARTICULAR PURPOSE, TITLE AND NON-INFRINGEMENT. IN NO EVENT
    SHALL THE COPYRIGHT HOLDERS OR ANYONE DISTRIBUTING THE SOFTWARE BE LIABLE
    FOR ANY DAMAGES OR OTHER LIABILITY, WHETHER IN CONTRACT, TORT OR OTHERWISE,
    ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
    DEALINGS IN THE SOFTWARE.

    2. The MIT License
    ===============================================================================

    Copyright (c) 2006, 2007 Marcin Kalicinski

    Permission is hereby granted, free of charge, to any person obtaining a copy
    of this software and associated documentation files (the "Software"), to deal
    in the Software without restriction, including without limitation the rights
    to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies
    of the Software, and to permit persons to whom the Software is furnished to do so,
    subject to the following conditions:

    The above copyright notice and this permission notice shall be included in all
    copies or substantial portions of the Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
    IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
    FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
    THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
    LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
    OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
    IN THE SOFTWARE.

<a id="cgltf"></a>
### cgltf

Version 1.15 (https://github.com/jkuhlmann/cgltf), `src/3d/cgltf.h`, compiled into the engine
(glTF model loading).

    /* cgltf is distributed under MIT license:
     *
     * Copyright (c) 2018-2021 Johannes Kuhlmann

     * Permission is hereby granted, free of charge, to any person obtaining a copy
     * of this software and associated documentation files (the "Software"), to deal
     * in the Software without restriction, including without limitation the rights
     * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
     * copies of the Software, and to permit persons to whom the Software is
     * furnished to do so, subject to the following conditions:

     * The above copyright notice and this permission notice shall be included in all
     * copies or substantial portions of the Software.

     * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
     * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
     * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
     * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
     * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
     * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
     * SOFTWARE.
     */

<a id="glad"></a>
### glad and khrplatform.h

The desktop engine's OpenGL loader (`src/3d/glad.c`, `src/3d/glad/glad.h`: OpenGL 3.3 core and
OpenGL ES 3.0 in one header, #731) was generated by glad 0.1.36 (https://github.com/Dav1dde/glad,
generator MIT) with `--profile=core --api=gl=3.3,gles2=3.0 --spec=gl --extensions= --reproducible`,
that is, from the `gl.xml` registry packaged with glad 0.1.36; the generated files carry no
license notice.
They include the Khronos Group's `khrplatform.h` (`src/3d/KHR/khrplatform.h`):

    ** Copyright (c) 2008-2018 The Khronos Group Inc.
    **
    ** Permission is hereby granted, free of charge, to any person obtaining a
    ** copy of this software and/or associated documentation files (the
    ** "Materials"), to deal in the Materials without restriction, including
    ** without limitation the rights to use, copy, modify, merge, publish,
    ** distribute, sublicense, and/or sell copies of the Materials, and to
    ** permit persons to whom the Materials are furnished to do so, subject to
    ** the following conditions:
    **
    ** The above copyright notice and this permission notice shall be included
    ** in all copies or substantial portions of the Materials.
    **
    ** THE MATERIALS ARE PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
    ** EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
    ** MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
    ** IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
    ** CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
    ** TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE

<a id="libghostty-vt"></a>
### libghostty-vt (Ghostty) and the code compiled into it

* libghostty-vt is Ghostty's terminal-emulation library, MIT-licensed. It is built from the
  `modules/ghostty` submodule: the fork https://github.com/jmccardle/ghostty, branch
  `emscripten-lib-vt-1.0.1`, which is upstream https://github.com/ghostty-org/ghostty at
  `vt-1.0.1` plus the commits that make it build for Emscripten. The exact commit is the one the
  submodule pins.
* It is compiled with Zig 0.17.1 by `tools/build_libghostty.sh`, one static archive per target
  (Linux x86_64, Linux aarch64, Windows x86_64, WebAssembly), and linked statically into the
  engine, so it ships inside the `mcrogueface` executable (or the `.wasm` file) and adds no
  library to a package.
* The static archive also contains the following third-party code, taken from
  `modules/ghostty/deps/libghostty-vt-third-party.json` (entries marked "linked") and checked
  against the archive's members (`wuffs`, `simdutf`, `highway`, and the Zig object holding
  Ghostty, the Zig standard library and the uucode tables). Where a project offers a choice of
  licenses ("OR"), the license text reproduced is the one we take it under.
  - Wuffs 0.4.0-alpha.10: Apache-2.0 OR MIT; taken under MIT.
  - simdutf 9.0.0: Apache-2.0 OR MIT; taken under MIT.
  - Highway 1.2.0: Apache-2.0 OR BSD-3-Clause; taken under BSD-3-Clause.
  - uucode 0.2.0: MIT; its Unicode data tables are under the Unicode License v3.
  - translate-c 2.0.0 (its C builtin helpers): MIT.
  - The Zig standard library: MIT. Code the Zig compiler emits into the Zig object itself (on
    Linux aarch64, a private `memset`) is under the same Zig license.
  - Zig's compiler runtime (compiler-rt) and Zig's UBSan runtime are not shipped on any target.
    The build removes the compiler-rt member, because its weak `memcpy`/`memset`/... would
    replace the C library's, and no target needs any of its helpers (#708, #716); the fork
    bundles the UBSan runtime only in Debug and ReleaseSafe builds, and ours are ReleaseFast.
  - Bjoern Hoehrmann's DFA UTF-8 decoder, on which Ghostty's and uucode's decoders are based: MIT.
* A build-time-only tool (the aro C frontend, used by translate-c) ships nothing.

#### Ghostty

    MIT License

    Copyright (c) 2024 Mitchell Hashimoto, Ghostty contributors

    Permission is hereby granted, free of charge, to any person obtaining a copy
    of this software and associated documentation files (the "Software"), to deal
    in the Software without restriction, including without limitation the rights
    to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
    copies of the Software, and to permit persons to whom the Software is
    furnished to do so, subject to the following conditions:

    The above copyright notice and this permission notice shall be included in all
    copies or substantial portions of the Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
    IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
    FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
    AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
    LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
    OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
    SOFTWARE.

#### Wuffs

    Copyright 2023 The Wuffs Authors

    Permission is hereby granted, free of charge, to any
    person obtaining a copy of this software and associated
    documentation files (the "Software"), to deal in the
    Software without restriction, including without
    limitation the rights to use, copy, modify, merge,
    publish, distribute, sublicense, and/or sell copies of
    the Software, and to permit persons to whom the Software
    is furnished to do so, subject to the following
    conditions:

    The above copyright notice and this permission notice
    shall be included in all copies or substantial portions
    of the Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF
    ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED
    TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A
    PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT
    SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
    CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION
    OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR
    IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
    DEALINGS IN THE SOFTWARE.

#### simdutf

    Copyright 2021 The simdutf authors

    Permission is hereby granted, free of charge, to any person obtaining a copy of
    this software and associated documentation files (the "Software"), to deal in
    the Software without restriction, including without limitation the rights to
    use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of
    the Software, and to permit persons to whom the Software is furnished to do so,
    subject to the following conditions:

    The above copyright notice and this permission notice shall be included in all
    copies or substantial portions of the Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
    IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS
    FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
    COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER
    IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
    CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

#### Highway

    Copyright (c) The Highway Project Authors. All rights reserved.

    Redistribution and use in source and binary forms, with or without modification,
    are permitted provided that the following conditions are met:

    1.  Redistributions of source code must retain the above copyright notice, this
        list of conditions and the following disclaimer.

    2.  Redistributions in binary form must reproduce the above copyright notice,
        this list of conditions and the following disclaimer in the documentation
        and/or other materials provided with the distribution.

    3.  Neither the name of the copyright holder nor the names of its
        contributors may be used to endorse or promote products derived from
        this software without specific prior written permission.

    THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
    AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
    IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
    DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
    FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
    DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
    SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
    CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
    OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
    OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

#### uucode

    MIT License

    Copyright (c) 2026 Jacob Sandlund

    Permission is hereby granted, free of charge, to any person obtaining a copy of
    this software and associated documentation files (the "Software"), to deal in
    the Software without restriction, including without limitation the rights to
    use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies
    of the Software, and to permit persons to whom the Software is furnished to do
    so, subject to the following conditions:

    The above copyright notice and this permission notice shall be included in all
    copies or substantial portions of the Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
    IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
    FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
    AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
    LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
    OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
    SOFTWARE.


#### Unicode License v3 (data tables compiled into uucode's output)

    UNICODE LICENSE V3

    COPYRIGHT AND PERMISSION NOTICE

    Copyright © 1991-2023 Unicode, Inc.

    NOTICE TO USER: Carefully read the following legal agreement. BY
    DOWNLOADING, INSTALLING, COPYING OR OTHERWISE USING DATA FILES, AND/OR
    SOFTWARE, YOU UNEQUIVOCALLY ACCEPT, AND AGREE TO BE BOUND BY, ALL OF THE
    TERMS AND CONDITIONS OF THIS AGREEMENT. IF YOU DO NOT AGREE, DO NOT
    DOWNLOAD, INSTALL, COPY, DISTRIBUTE OR USE THE DATA FILES OR SOFTWARE.

    Permission is hereby granted, free of charge, to any person obtaining a
    copy of data files and any associated documentation (the "Data Files") or
    software and any associated documentation (the "Software") to deal in the
    Data Files or Software without restriction, including without limitation
    the rights to use, copy, modify, merge, publish, distribute, and/or sell
    copies of the Data Files or Software, and to permit persons to whom the
    Data Files or Software are furnished to do so, provided that either (a)
    this copyright and permission notice appear with all copies of the Data
    Files or Software, or (b) this copyright and permission notice appear in
    associated Documentation.

    THE DATA FILES AND SOFTWARE ARE PROVIDED "AS IS", WITHOUT WARRANTY OF ANY
    KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
    MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT OF
    THIRD PARTY RIGHTS.

    IN NO EVENT SHALL THE COPYRIGHT HOLDER OR HOLDERS INCLUDED IN THIS NOTICE
    BE LIABLE FOR ANY CLAIM, OR ANY SPECIAL INDIRECT OR CONSEQUENTIAL DAMAGES,
    OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS,
    WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION,
    ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THE DATA
    FILES OR SOFTWARE.

    Except as contained in this notice, the name of a copyright holder shall
    not be used in advertising or otherwise to promote the sale, use or other
    dealings in these Data Files or Software without prior written
    authorization of the copyright holder.

#### translate-c and the Zig standard library

    The MIT License (Expat)

    Copyright (c) Zig contributors

    Permission is hereby granted, free of charge, to any person obtaining a copy
    of this software and associated documentation files (the "Software"), to deal
    in the Software without restriction, including without limitation the rights
    to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
    copies of the Software, and to permit persons to whom the Software is
    furnished to do so, subject to the following conditions:

    The above copyright notice and this permission notice shall be included in
    all copies or substantial portions of the Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
    IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
    FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
    AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
    LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
    OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
    THE SOFTWARE.

#### Bjoern Hoehrmann's UTF-8 decoder (http://bjoern.hoehrmann.de/utf-8/decoder/dfa/)

    Copyright (c) 2008-2009 Bjoern Hoehrmann <bjoern@hoehrmann.de>

    Permission is hereby granted, free of charge, to any person obtaining a copy
    of this software and associated documentation files (the "Software"), to deal
    in the Software without restriction, including without limitation the rights
    to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
    copies of the Software, and to permit persons to whom the Software is
    furnished to do so, subject to the following conditions:

    The above copyright notice and this permission notice shall be included in all
    copies or substantial portions of the Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
    IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
    FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
    AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
    LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
    OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
    SOFTWARE.

<a id="mingw-w64"></a>
### MinGW-w64 runtime

* The Windows binaries other than python.org's are built with MinGW-w64 12.0.0 (Debian's
  `mingw-w64` packages, https://www.mingw-w64.org), whose C runtime startup code is linked
  into each of them. Most of that runtime is under the Zope Public License 2.1 below, the rest
  in the public domain or under permissive licenses named in its sources.
* `libwinpthread-1.dll` is MinGW-w64's winpthreads library, under the MIT license below;
  its `pthread.h` is under the Lockless Inc. BSD 3-Clause license, and one file under the
  University of California's BSD 3-Clause license, both below.

#### Zope Public License 2.1 (MinGW-w64 runtime)

    Copyright (c) 2009-2016 the mingw-w64 project

    Redistribution and use in source and binary forms, with or without
    modification, are permitted provided that the following conditions
    are met:

       1. Redistributions in source code must retain the accompanying
          copyright notice, this list of conditions, and the following
          disclaimer.
       2. Redistributions in binary form must reproduce the accompanying
          copyright notice, this list of conditions, and the following
          disclaimer in the documentation and/or other materials provided
          with the distribution.
       3. Names of the copyright holders must not be used to endorse or
          promote products derived from this software without prior
          written permission from the copyright holders.
       4. The right to distribute this software or to use it for any
          purpose does not give you the right to use Servicemarks (sm) or
          Trademarks (tm) of the copyright holders.  Use of them is
          covered by separate agreement with the copyright holders.
       5. If any files are modified, you must cause the modified files to
          carry prominent notices stating that you changed the files and
          the date of any change.

    Disclaimer

    THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS ``AS IS'' AND ANY
    EXPRESSED OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
    IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
    PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDERS BE
    LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
    CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
    SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR
    BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
    WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE
    OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE,
    EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

#### winpthreads

    Copyright (c) 2011-2016 mingw-w64 project

    Permission is hereby granted, free of charge, to any person obtaining
    a copy of this software and associated documentation files (the
    "Software"), to deal in the Software without restriction, including
    without limitation the rights to use, copy, modify, merge, publish,
    distribute, sublicense, and/or sell copies of the Software, and to
    permit persons to whom the Software is furnished to do so, subject to
    the following conditions:

    The above copyright notice and this permission notice shall be
    included in all copies or substantial portions of the Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
    EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
    MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
    NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS
    BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN
    ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
    CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
    SOFTWARE.

#### winpthreads' pthread.h

    Copyright (c) 2010 Lockless Inc.

    Redistribution and use in source and binary forms, with or without
    modification, are permitted provided that the following conditions
    are met:

     * Redistributions of source code must retain the above copyright
       notice, this list of conditions and the following disclaimer.
     * Redistributions in binary form must reproduce the above copyright
       notice, this list of conditions and the following disclaimer in
       the documentation and/or other materials provided with the
       distribution.
     * Neither the name of Lockless Inc. nor the names of its
       contributors may be used to endorse or promote products derived
       from this software without specific prior written permission.

    THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
    "AS IS" AN ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
    LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
    A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
    HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT,
    INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING,
    BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS
    OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED
    AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
    LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY
    WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
    POSSIBILITY OF SUCH DAMAGE.

#### winpthreads' dll_math.c

    Copyright (c) 1992, 1993 The Regents of the University of California.
    All rights reserved.

    Redistribution and use in source and binary forms, with or without
    modification, are permitted provided that the following conditions
    are met:
    1. Redistributions of source code must retain the above copyright
       notice, this list of conditions and the following disclaimer.
    2. Redistributions in binary form must reproduce the above copyright
       notice, this list of conditions and the following disclaimer in
       the documentation and/or other materials provided with the
       distribution.
    4. Neither the name of the University nor the names of its
       contributors may be used to endorse or promote products derived
       from this software without specific prior written permission.

    THIS SOFTWARE IS PROVIDED BY THE REGENTS AND CONTRIBUTORS ``AS IS''
    AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
    THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A
    PARTICULAR PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL THE REGENTS OR
    CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
    EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
    PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
    PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
    OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
    (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
    OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

<a id="gcc-runtime"></a>
### GCC runtime libraries

libstdc++ and libgcc from GCC 14 (https://gcc.gnu.org) are linked statically into the
MinGW-built Windows binaries. They are under the GNU GPL version 3 with the GCC Runtime Library
Exception, version 3.1, which permits distributing the resulting programs under terms of our
choice; it requires no notice in them.

<a id="sdl3"></a>
### SDL 3

SDL 3.4.22 (https://libsdl.org), built from the `modules/SDL` submodule at the tag
`release-3.4.22` (`tools/sdl3_common.sh`): `lib/libSDL3.so.0` in a Linux package, `SDL3.dll`
in a Windows one, and linked statically into `mcrogueface.wasm` in a web one
(built for Emscripten by `tools/build_deps_wasm.sh`; the HIDAPI and libm notices below apply to
the desktop libraries, the web build links neither).

    Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

    This software is provided 'as-is', without any express or implied
    warranty.  In no event will the authors be held liable for any damages
    arising from the use of this software.

    Permission is granted to anyone to use this software for any purpose,
    including commercial applications, and to alter it and redistribute it
    freely, subject to the following restrictions:

    1. The origin of this software must not be misrepresented; you must not
       claim that you wrote the original software. If you use this software
       in a product, an acknowledgment in the product documentation would be
       appreciated but is not required.
    2. Altered source versions must be plainly marked as such, and must not be
       misrepresented as being the original software.
    3. This notice may not be removed or altered from any source distribution.

SDL compiles in HIDAPI (`src/hidapi`, for game controllers), which its authors offer under a
choice of the GPL 3.0, a BSD-style license or the original HIDAPI license; McRogueFace takes it
under the original license:

     HIDAPI - Multi-Platform library for
     communication with HID devices.

     Copyright 2009, Alan Ott, Signal 11 Software.
     All Rights Reserved.

     This software may be used by anyone for any reason so
     long as the copyright notice in the source files
     remains intact.

It compiles in Adrien Descamps's yuv2rgb (`src/video/yuv2rgb`, YUV texture conversion):

    Copyright (c) 2016, Adrien Descamps
    All rights reserved.

    Redistribution and use in source and binary forms, with or without
    modification, are permitted provided that the following conditions are met:

    * Redistributions of source code must retain the above copyright notice, this
      list of conditions and the following disclaimer.

    * Redistributions in binary form must reproduce the above copyright notice,
      this list of conditions and the following disclaimer in the documentation
      and/or other materials provided with the distribution.

    * Neither the name of yuv2rgb nor the names of its
      contributors may be used to endorse or promote products derived from
      this software without specific prior written permission.

    THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
    AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
    IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
    DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
    FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
    DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
    SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
    CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
    OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
    OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

And math functions from FreeBSD's libm (`src/libm`), under the SunPro notice they carry:

    Copyright (C) 1993 by Sun Microsystems, Inc. All rights reserved.

    Developed at SunPro, a Sun Microsystems, Inc. business.
    Permission to use, copy, modify, and distribute this
    software is freely granted, provided that this notice
    is preserved.

<a id="sdl3-mixer"></a>
### SDL_mixer 3

SDL_mixer 3.2.6 (https://github.com/libsdl-org/SDL_mixer), built from the `modules/SDL_mixer`
submodule at the tag `release-3.2.6` with its built-in decoders only (WAV, dr_flac, dr_mp3,
stb_vorbis; every external codec library off, `tools/sdl3_common.sh`): `lib/libSDL3_mixer.so.0`
in a Linux package, `SDL3_mixer.dll` in a Windows one, and linked statically
into `mcrogueface.wasm` in a web one.

    Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

    This software is provided 'as-is', without any express or implied
    warranty.  In no event will the authors be held liable for any damages
    arising from the use of this software.

    Permission is granted to anyone to use this software for any purpose,
    including commercial applications, and to alter it and redistribute it
    freely, subject to the following restrictions:

    1. The origin of this software must not be misrepresented; you must not
       claim that you wrote the original software. If you use this software
       in a product, an acknowledgment in the product documentation would be
       appreciated but is not required.
    2. Altered source versions must be plainly marked as such, and must not be
       misrepresented as being the original software.
    3. This notice may not be removed or altered from any source distribution.

<a id="dr-libs"></a>
### dr_flac and dr_mp3

dr_flac 0.13.5 and dr_mp3 0.7.5 (https://github.com/mackron/dr_libs), the copies in SDL_mixer
3.2.6 (`src/dr_libs`), compiled into SDL_mixer 3. Each is offered under a choice of public domain
(the Unlicense) or MIT No Attribution, neither of which requires a notice. Copyright 2023 David
Reid.

<a id="stb-vorbis"></a>
### stb_vorbis

stb_vorbis 1.25 (https://github.com/nothings/stb), the copy in SDL_mixer 3.2.6
(`src/stb_vorbis`), compiled into SDL_mixer 3, decodes Ogg Vorbis. It is offered under the same
choice of the MIT license or public domain as the other stb libraries (`stb`, above);
McRogueFace takes it as public domain.

<a id="bzip2"></a>
### bzip2

bzip2 1.0.6 (https://sourceware.org/bzip2/), Emscripten's port, linked into the web build for
Python's `bz2` module. (On Windows, python.org's `_bz2.pyd` contains bzip2 1.0.8; its notice is
in `PYTHON-LICENSE.txt`.)

    --------------------------------------------------------------------------

    This program, "bzip2", the associated library "libbzip2", and all
    documentation, are copyright (C) 1996-2010 Julian R Seward.  All
    rights reserved.

    Redistribution and use in source and binary forms, with or without
    modification, are permitted provided that the following conditions
    are met:

    1. Redistributions of source code must retain the above copyright
       notice, this list of conditions and the following disclaimer.

    2. The origin of this software must not be misrepresented; you must
       not claim that you wrote the original software.  If you use this
       software in a product, an acknowledgment in the product
       documentation would be appreciated but is not required.

    3. Altered source versions must be plainly marked as such, and must
       not be misrepresented as being the original software.

    4. The name of the author may not be used to endorse or promote
       products derived from this software without specific prior written
       permission.

    THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS
    OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
    WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
    ARE DISCLAIMED.  IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY
    DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
    DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE
    GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
    INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
    WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
    NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
    SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

    Julian Seward, jseward@bzip.org
    bzip2/libbzip2 version 1.0.6 of 6 September 2010

    --------------------------------------------------------------------------

<a id="emscripten"></a>
### Emscripten runtime

The web build is compiled with Emscripten 5.0.0 (https://emscripten.org). `mcrogueface.js` and
`mcrogueface.wasm` contain Emscripten's runtime: its JavaScript support code (MIT or
University of Illinois/NCSA, with a portion of Node.js under MIT), its C library, based on musl
(MIT), its other system libraries (HTML5, GL, sockets, stubs; MIT or NCSA, as the rest of
Emscripten), its malloc, dlmalloc 2.8.6 (Doug Lea, released to the public domain under CC0,
which requires no notice), and LLVM's libc++, libc++abi and compiler-rt, which are under the
Apache License 2.0 with LLVM Exceptions; the exception waives the notice requirement for compiled
code, so their text is not reproduced. Emscripten's MIT license, the Node.js notice and musl's license:

    Copyright (c) 2010-2014 Emscripten authors, see AUTHORS file.

    Permission is hereby granted, free of charge, to any person obtaining a copy
    of this software and associated documentation files (the "Software"), to deal
    in the Software without restriction, including without limitation the rights
    to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
    copies of the Software, and to permit persons to whom the Software is
    furnished to do so, subject to the following conditions:

    The above copyright notice and this permission notice shall be included in
    all copies or substantial portions of the Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
    IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
    FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
    AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
    LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
    OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN

    This program uses portions of Node.js source code located in src/library_path.js,
    in accordance with the terms of the MIT license. Node's license follows:

        """
            Copyright Joyent, Inc. and other Node contributors. All rights reserved.
            Permission is hereby granted, free of charge, to any person obtaining a copy
            of this software and associated documentation files (the "Software"), to
            deal in the Software without restriction, including without limitation the
            rights to use, copy, modify, merge, publish, distribute, sublicense, and/or
            sell copies of the Software, and to permit persons to whom the Software is
            furnished to do so, subject to the following conditions:

            The above copyright notice and this permission notice shall be included in
            all copies or substantial portions of the Software.

            THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
            IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
            FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
            AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
            LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
            FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
            IN THE SOFTWARE.

    musl as a whole is licensed under the following standard MIT license:

    ----------------------------------------------------------------------
    Copyright © 2005-2020 Rich Felker, et al.

    Permission is hereby granted, free of charge, to any person obtaining
    a copy of this software and associated documentation files (the
    "Software"), to deal in the Software without restriction, including
    without limitation the rights to use, copy, modify, merge, publish,
    distribute, sublicense, and/or sell copies of the Software, and to
    permit persons to whom the Software is furnished to do so, subject to
    the following conditions:

    The above copyright notice and this permission notice shall be
    included in all copies or substantial portions of the Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
    EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
    MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
    IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
    CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
    TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
    SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
    ----------------------------------------------------------------------

## Assets

<a id="mcrogueface-mono"></a>
### McRogueFace Mono typeface (`assets/McRogueFaceMono-Regular.ttf`)

The engine font (`mcrfpy.default_font`). It is a modified version of JuliaMono Regular
v0.63.2 (https://github.com/cormullion/juliamono): a subset to the Unicode blocks the engine
draws, with its OpenType layout features removed and its names changed. "JuliaMono" is a
Reserved Font Name, so the modified font is named McRogueFace Mono. `tools/build_font.py`
makes it from the pinned upstream release.

Copyright 2020 - 2026 The JuliaMono Project Authors (https://github.com/cormullion/juliamono),
with Reserved Font Name JuliaMono. Licensed under the SIL Open Font License, Version 1.1.
The license ships next to the font as `assets/McRogueFaceMono-OFL.txt` (in the web package,
inside `mcrogueface.data`), and is reproduced here:

    Copyright (c) 2020 - 2023, cormullion
    with Reserved Font Name JuliaMono.

    This Font Software is licensed under the SIL Open Font License, Version 1.1.
    This license is copied below, and is also available with a FAQ at:
    http://scripts.sil.org/OFL

    -----------------------------------------------------------
    SIL OPEN FONT LICENSE Version 1.1 - 26 February 2007
    -----------------------------------------------------------

    PREAMBLE
    The goals of the Open Font License (OFL) are to stimulate worldwide
    development of collaborative font projects, to support the font creation
    efforts of academic and linguistic communities, and to provide a free and
    open framework in which fonts may be shared and improved in partnership
    with others.

    The OFL allows the licensed fonts to be used, studied, modified and
    redistributed freely as long as they are not sold by themselves. The
    fonts, including any derivative works, can be bundled, embedded,
    redistributed and/or sold with any software provided that any reserved
    names are not used by derivative works. The fonts and derivatives,
    however, cannot be released under any other type of license. The
    requirement for fonts to remain under this license does not apply
    to any document created using the fonts or their derivatives.

    DEFINITIONS
    "Font Software" refers to the set of files released by the Copyright
    Holder(s) under this license and clearly marked as such. This may
    include source files, build scripts and documentation.

    "Reserved Font Name" refers to any names specified as such after the
    copyright statement(s).

    "Original Version" refers to the collection of Font Software components as
    distributed by the Copyright Holder(s).

    "Modified Version" refers to any derivative made by adding to, deleting,
    or substituting -- in part or in whole -- any of the components of the
    Original Version, by changing formats or by porting the Font Software to a
    new environment.

    "Author" refers to any designer, engineer, programmer, technical
    writer or other person who contributed to the Font Software.

    PERMISSION & CONDITIONS
    Permission is hereby granted, free of charge, to any person obtaining
    a copy of the Font Software, to use, study, copy, merge, embed, modify,
    redistribute, and sell modified and unmodified copies of the Font
    Software, subject to the following conditions:

    1) Neither the Font Software nor any of its individual components,
    in Original or Modified Versions, may be sold by itself.

    2) Original or Modified Versions of the Font Software may be bundled,
    redistributed and/or sold with any software, provided that each copy
    contains the above copyright notice and this license. These can be
    included either as stand-alone text files, human-readable headers or
    in the appropriate machine-readable metadata fields within text or
    binary files as long as those fields can be easily viewed by the user.

    3) No Modified Version of the Font Software may use the Reserved Font
    Name(s) unless explicit written permission is granted by the corresponding
    Copyright Holder. This restriction only applies to the primary font name as
    presented to the users.

    4) The name(s) of the Copyright Holder(s) or the Author(s) of the Font
    Software shall not be used to promote, endorse or advertise any
    Modified Version, except to acknowledge the contribution(s) of the
    Copyright Holder(s) and the Author(s) or with their explicit written
    permission.

    5) The Font Software, modified or unmodified, in part or in whole,
    must be distributed entirely under this license, and must not be
    distributed under any other license. The requirement for fonts to
    remain under this license does not apply to any document created
    using the Font Software.

    TERMINATION
    This license becomes null and void if any of the above conditions are
    not met.

    DISCLAIMER
    THE FONT SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
    EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO ANY WARRANTIES OF
    MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT
    OF COPYRIGHT, PATENT, TRADEMARK, OR OTHER RIGHT. IN NO EVENT SHALL THE
    COPYRIGHT HOLDER BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY,
    INCLUDING ANY GENERAL, SPECIAL, INDIRECT, INCIDENTAL, OR CONSEQUENTIAL
    DAMAGES, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
    FROM, OUT OF THE USE OR INABILITY TO USE THE FONT SOFTWARE OR FROM
    OTHER DEALINGS IN THE FONT SOFTWARE.

<a id="kenney-tiny-dungeon"></a>
### Kenney Tiny Dungeon (`assets/kenney_tinydungeon.png`)

The default texture (`mcrfpy.default_texture`), from Kenney's Tiny Dungeon
(https://kenney.nl/assets/tiny-dungeon), released under Creative Commons CC0 1.0 Universal
(public domain dedication). No notice is required; credit to Kenney (www.kenney.nl).

`assets/tinydungeon.tsx` is the Tiled tileset description for that image (tile size, count
and names), written for this project and offered under the same CC0 1.0 dedication.

<a id="splat-sound"></a>
### Splat sound (`assets/sfx/splat1.ogg`)

A short excerpt, re-encoded as Ogg Vorbis, of "Various Mushy Impacts or Wet Splats"
(https://freesound.org/s/394872/), released on Freesound under Creative Commons CC0 1.0
Universal (public domain dedication). The file's own Vorbis comment carries the URL and the
licence. No notice is required. It is the sound the examples and the test suite load
(`Sound`, `SoundBuffer`, `Music`).

<a id="sample-models"></a>
### Sample glTF models (`assets/models/crystal.glb`, `assets/models/sprout.glb`)

A static mesh (a faceted crystal) and a skinned, animated one (a sprout with three joints and
the clips `idle` and `walk`), for `Model3D(path)`, the 3D guide and the test suite. They are
McRogueFace's own work, written out by `tools/build_sample_models.py`, and are under the
engine's MIT license ([LICENSE.md](LICENSE.md)), not third-party material; they are listed
here so that every shipped asset has an entry.

### Test fonts (`tests/assets/fonts/`)

Used only by the test suite, not shipped in game builds.

- `DejaVuSansMono.ttf`, `DejaVuSansMono-Bold.ttf`, `DejaVuSansMono-Oblique.ttf`: DejaVu Sans Mono, Bitstream Vera license
  (free to use, copy and redistribute; DejaVu changes are public domain). Text in `DejaVu-LICENSE.txt`.
- `DroidSansFallback-subset.ttf`: a seven-glyph subset (space, A-C and four CJK characters) of Droid Sans
  Fallback, Copyright 2006-2010 Google Corp., Apache License 2.0. Made with
  `pyftsubset --unicodes=U+0020,U+0041-0043,U+4E2D,U+6587,U+65E5,U+672C --name-IDs='*' --notdef-outline`.
  Notice in `DroidSansFallback-LICENSE.txt`.
