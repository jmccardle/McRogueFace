# Minimum version of CMake required
cmake_minimum_required(VERSION 3.14)

# Project name
project(McRogueFace)

# Specify the C++ standard
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED True)

# The backend (#755): what implements the render device, the window/platform layer and audio
# (src/backend/<name>/, the only code that names a backend library).
#   sfml  SFML 2.6 on the desktop; on the web (MCRF_SDL2) the same backend compiled over the
#         SDL2 + OpenGL ES 2 shim (src/platform/SDL2Types.h).
#   sdl3  SDL3 + OpenGL 3.3 core / GLES 3.0 + SDL_mixer 3 (src/backend/sdl3/, #731), desktop
#         and web, built from the modules/SDL and modules/SDL_mixer submodules
#         (tools/build_deps*.sh). Being built: until step B4 it draws nothing (its device
#         refuses as the null device does).
#   null  No window system, no rasterizer, no audio device (src/backend/null/): links no SFML,
#         GL or X11. Runs --headless only; anything that draws or reads pixels raises.
set(MCRF_BACKEND "sfml" CACHE STRING "Render/platform/audio backend: sfml, sdl3 or null")
set_property(CACHE MCRF_BACKEND PROPERTY STRINGS sfml sdl3 null)

# SDL2 backend option (SDL2 + OpenGL ES 2 - for Emscripten/WebGL, Android, cross-platform)
option(MCRF_SDL2 "Build with SDL2+OpenGL ES 2 backend instead of SFML" OFF)

# Playground mode - minimal scripts for web playground (REPL-focused)
option(MCRF_PLAYGROUND "Build with minimal playground scripts instead of full game" OFF)

# Demo mode - self-contained demo game for web showcase
option(MCRF_DEMO "Build with demo scripts (web showcase)" OFF)

# Game shell mode - fullscreen canvas, no REPL chrome (for itch.io / standalone web games)
option(MCRF_GAME_SHELL "Use minimal game-only HTML shell (no REPL)" OFF)

# Debug/sanitizer build options
option(MCRF_SANITIZE_ADDRESS "Build with AddressSanitizer" OFF)
option(MCRF_SANITIZE_UNDEFINED "Build with UBSan" OFF)
option(MCRF_SANITIZE_THREAD "Build with ThreadSanitizer" OFF)
option(MCRF_DEBUG_PYTHON "Link against pydebug CPython (python3.Xd from __lib_debug/, or 3.Xtd from __lib_tsan/)" OFF)
option(MCRF_FREE_THREADED_PYTHON "Link against free-threaded CPython (python3.Xt from __lib_ft/, or 3.Xtd from __lib_tsan/)" OFF)
option(MCRF_WASM_DEBUG "Build WASM with DWARF debug info and source maps" OFF)
option(MCRF_FUZZER "Build with libFuzzer coverage instrumentation for atheris" OFF)
option(MCRF_PROFILE "Profiling build for perf/Callgrind (use with RelWithDebInfo; forces MCRF_FRAME_POINTERS)" OFF)
# #730: the _mcrf_testhooks builtin module (src/testhooks/), which drives native-only widget paths
# for tests. Debug and sanitizer builds turn it on (Makefile); a release or package never carries
# it (runtime.check_no_test_hooks refuses such a binary), and mcrfpy is identical either way.
option(MCRF_TEST_HOOKS "Build the _mcrf_testhooks module for tests (never for release)" OFF)
option(MCRF_FRAME_POINTERS "Keep the frame-pointer chain so perf/eBPF/gdb can unwind engine <-> Python stacks (PEP 831)" ON)

if(NOT MCRF_BACKEND MATCHES "^(sfml|sdl3|null)$")
    message(FATAL_ERROR "MCRF_BACKEND must be sfml, sdl3 or null, not '${MCRF_BACKEND}'")
endif()
if(MCRF_BACKEND STREQUAL "sdl3")
    if(MCRF_SDL2)
        message(FATAL_ERROR "MCRF_SDL2 is the sfml backend over the SDL2 shim; it does not go "
            "with MCRF_BACKEND=sdl3")
    endif()
endif()
if(MCRF_BACKEND STREQUAL "null")
    if(MCRF_SDL2 OR EMSCRIPTEN OR WIN32)
        message(FATAL_ERROR "MCRF_BACKEND=null is a native Linux build: the web uses the sfml "
            "backend over the SDL2 shim, and Windows the sfml backend")
    endif()
    if(MCRF_TEST_HOOKS)
        # _mcrf_testhooks compares the device with the backend library's own drawing
        # (testhooks/BackendReference.h); a backend that draws nothing has no reference.
        message(FATAL_ERROR "MCRF_TEST_HOOKS needs a backend that rasterises (not MCRF_BACKEND=null)")
    endif()
endif()

# Validate mutually exclusive sanitizers
if(MCRF_SANITIZE_ADDRESS AND MCRF_SANITIZE_THREAD)
    message(FATAL_ERROR "ASan and TSan are mutually exclusive. Use one or the other.")
endif()

# Embedded CPython version. Library names, DLL names and stdlib paths below are
# all derived from this; bump it together with the modules/cpython submodule.
set(MCRF_PYTHON_VERSION "3.15" CACHE STRING "Embedded CPython major.minor (must match modules/cpython)")
string(REPLACE "." "" MCRF_PYTHON_NODOT "${MCRF_PYTHON_VERSION}")

# Which CPython variant to embed (Linux native builds). Each lives in its own
# dir, built by tools/build_python.sh, and is overlaid on __lib/ at post-build:
#   default             python3.X    __lib/        (no flag)
#   free-threaded       python3.Xt   __lib_ft/     (--free-threaded)
#   pydebug             python3.Xd   __lib_debug/  (--debug)  make debug/asan/fuzz
#   free-threaded+debug python3.Xtd  __lib_tsan/   (--tsan)   make tsan
set(MCRF_PYTHON_ABI "")
if(MCRF_FREE_THREADED_PYTHON)
    string(APPEND MCRF_PYTHON_ABI "t")
endif()
if(MCRF_DEBUG_PYTHON)
    string(APPEND MCRF_PYTHON_ABI "d")
endif()
if(MCRF_PYTHON_ABI STREQUAL "td")
    set(_mcrf_py_dir "__lib_tsan")
    set(_mcrf_py_flag "--tsan")
elseif(MCRF_PYTHON_ABI STREQUAL "d")
    set(_mcrf_py_dir "__lib_debug")
    set(_mcrf_py_flag "--debug")
elseif(MCRF_PYTHON_ABI STREQUAL "t")
    set(_mcrf_py_dir "__lib_ft")
    set(_mcrf_py_flag "--free-threaded")
else()
    set(_mcrf_py_dir "__lib")
    set(_mcrf_py_flag "")
endif()
set(MCRF_PYTHON_LIB_DIR "${CMAKE_SOURCE_DIR}/${_mcrf_py_dir}")
set(PYTHON_LIB "python${MCRF_PYTHON_VERSION}${MCRF_PYTHON_ABI}")
if(NOT MCRF_PYTHON_ABI STREQUAL "" AND NOT EMSCRIPTEN AND NOT WIN32)
    if(NOT EXISTS "${MCRF_PYTHON_LIB_DIR}/lib${PYTHON_LIB}.so.1.0")
        message(FATAL_ERROR
            "${_mcrf_py_dir}/lib${PYTHON_LIB}.so.1.0 not found.\n"
            "Build it first: tools/build_python.sh ${_mcrf_py_flag}")
    endif()
    message(STATUS "Using CPython ${MCRF_PYTHON_VERSION}${MCRF_PYTHON_ABI} from ${_mcrf_py_dir}/")
endif()

# ASan builds link and ship an ASan+UBSan libtcod from tools/build_debug_libs.sh:
# __lib_asan/ (--asan, default compiler) for make asan, __lib_fuzz/ (--fuzz, clang-18)
# for make fuzz-build. Each links only into a build with the same compiler and
# sanitizer runtime, so neither may live in __lib_debug/, which the plain debug build
# links from. TSan's libtcod goes in __lib_tsan/, next to its CPython.
set(MCRF_ASAN_LIB_DIR "")
if((MCRF_SANITIZE_ADDRESS OR MCRF_FUZZER) AND NOT EMSCRIPTEN AND NOT WIN32)
    if(MCRF_FUZZER)
        set(_mcrf_asan_dir "__lib_fuzz")
        set(_mcrf_asan_flag "--fuzz")
    else()
        set(_mcrf_asan_dir "__lib_asan")
        set(_mcrf_asan_flag "--asan")
    endif()
    if(EXISTS "${CMAKE_SOURCE_DIR}/${_mcrf_asan_dir}/libtcod.so")
        set(MCRF_ASAN_LIB_DIR "${CMAKE_SOURCE_DIR}/${_mcrf_asan_dir}")
        link_directories(${MCRF_ASAN_LIB_DIR})  # first, so it wins over __lib/
        message(STATUS "Using the ASan-instrumented libtcod from ${_mcrf_asan_dir}/")
    else()
        message(WARNING "libtcod is not instrumented: ASan can't see bugs inside it (FOV, "
                        "pathfinding). Build it with: tools/build_debug_libs.sh ${_mcrf_asan_flag}")
    endif()
endif()

# Optional local -dev sysroot (tools/fetch_dev_headers.sh) for machines without
# root: headers and unversioned .so links for X11/GL/OpenAL/freetype.
set(MCRF_SYSROOT "$ENV{MCRF_SYSROOT}" CACHE PATH "Prefix with extra -dev packages (see tools/fetch_dev_headers.sh)")
if(MCRF_SYSROOT AND NOT EMSCRIPTEN AND NOT WIN32)
    list(APPEND CMAKE_PREFIX_PATH "${MCRF_SYSROOT}/usr")
    include_directories(SYSTEM "${MCRF_SYSROOT}/usr/include")
    message(STATUS "Using dev-header sysroot: ${MCRF_SYSROOT}")
endif()


# Emscripten builds: the sfml backend over the SDL2 shim, or the sdl3 backend
if(EMSCRIPTEN)
    if(NOT MCRF_SDL2 AND NOT MCRF_BACKEND STREQUAL "sdl3")
        message(FATAL_ERROR "A web build needs -DMCRF_SDL2=ON (the sfml backend over the SDL2 "
            "shim) or -DMCRF_BACKEND=sdl3")
    endif()
    if(MCRF_SDL2)
        message(STATUS "Emscripten detected - using the SDL2 shim")
    endif()
endif()

if(MCRF_SDL2)
    message(STATUS "Building with SDL2 backend - SDL2+OpenGL ES 2")
endif()

if(MCRF_PLAYGROUND)
    message(STATUS "Building in PLAYGROUND mode - minimal scripts for web REPL")
endif()

if(MCRF_BACKEND STREQUAL "null")
    message(STATUS "Building the null backend - no window, no rasterizer, no audio device (--headless only)")
endif()
if(MCRF_BACKEND STREQUAL "sdl3")
    message(STATUS "Building the sdl3 backend (SDL3 + SDL_mixer 3, #731)")
endif()

# Detect cross-compilation for Windows (MinGW)
if(CMAKE_CROSSCOMPILING AND WIN32)
    set(MCRF_CROSS_WINDOWS TRUE)
    message(STATUS "Cross-compiling for Windows using MinGW")
endif()

# Add include directories
include_directories(${CMAKE_SOURCE_DIR}/deps)
include_directories(SYSTEM ${CMAKE_SOURCE_DIR}/deps/libtcod)
include_directories(${CMAKE_SOURCE_DIR}/src)
include_directories(${CMAKE_SOURCE_DIR}/src/3d)
include_directories(${CMAKE_SOURCE_DIR}/src/platform)
include_directories(${CMAKE_SOURCE_DIR}/src/tiled)
include_directories(${CMAKE_SOURCE_DIR}/src/ldtk)
include_directories(${CMAKE_SOURCE_DIR}/src/audio)
include_directories(${CMAKE_SOURCE_DIR}/modules/RapidXML)
include_directories(${CMAKE_SOURCE_DIR}/modules/json/single_include)

# Python includes: use different paths for Windows vs Linux vs Emscripten
if(EMSCRIPTEN)
    # Emscripten build: use Python headers compiled for wasm32-emscripten
    # The pyconfig.h from cross-build has correct LONG_BIT and other settings
    set(PYTHON_WASM_BUILD "${CMAKE_SOURCE_DIR}/deps/cpython/cross-build/wasm32-emscripten/build/python")
    # Force-include wasm pyconfig.h BEFORE anything else to set correct platform defines
    add_compile_options(-include ${PYTHON_WASM_BUILD}/pyconfig.h)
    # Override LONG_BIT - Emscripten's limits.h incorrectly defines it as 64 for wasm32
    add_compile_definitions(LONG_BIT=32)
    # Include wasm build directory FIRST so its pyconfig.h is found by #include "pyconfig.h"
    include_directories(BEFORE ${PYTHON_WASM_BUILD})
    include_directories(${CMAKE_SOURCE_DIR}/deps/cpython/Include)
    message(STATUS "Using Emscripten Python from: ${PYTHON_WASM_BUILD}")
elseif(MCRF_CROSS_WINDOWS)
    # Windows cross-compilation: use cpython headers with PC/pyconfig.h
    # Problem: Python.h uses #include "pyconfig.h" which finds Include/pyconfig.h (Linux) first
    # Solution: Use -include to force Windows pyconfig.h to be included first
    # This defines MS_WINDOWS before Python.h is processed, ensuring correct struct layouts
    add_compile_options(-include ${CMAKE_SOURCE_DIR}/deps/cpython/PC/pyconfig.h)
    include_directories(${CMAKE_SOURCE_DIR}/deps/cpython/Include)
    include_directories(${CMAKE_SOURCE_DIR}/deps/cpython/PC)  # For other Windows-specific headers
    # Also include SFML (the sfml backend) and libtcod Windows headers
    if(MCRF_BACKEND STREQUAL "sfml")
        include_directories(${CMAKE_SOURCE_DIR}/__lib_windows/sfml/include)
    endif()
    include_directories(SYSTEM ${CMAKE_SOURCE_DIR}/__lib_windows/libtcod/include)
else()
    # Native builds (Linux/Windows): use existing Python setup.
    # The staged pyconfig.h (from tools/build_python.sh) must win over any
    # in-tree one, since the free-threaded variant defines Py_GIL_DISABLED.
    if(EXISTS "${MCRF_PYTHON_LIB_DIR}/include/pyconfig.h")
        include_directories(BEFORE ${MCRF_PYTHON_LIB_DIR}/include)
    endif()
    include_directories(${CMAKE_SOURCE_DIR}/deps/cpython)
    include_directories(${CMAKE_SOURCE_DIR}/deps/Python)
endif()

# Collect all the source files
file(GLOB_RECURSE SOURCES "src/*.cpp")
if(NOT MCRF_TEST_HOOKS)
    list(FILTER SOURCES EXCLUDE REGEX "/src/testhooks/")
    # The backend's half of the test hooks (#755 S11: testhooks/BackendReference.h)
    list(FILTER SOURCES EXCLUDE REGEX "/src/backend/[^/]+/[^/]*TestHooks\\.cpp$")
endif()
# Only the selected backend's directory (#755): each defines render::createDevice(), the
# platform functions and audio::platform_backend().
foreach(_mcrf_backend sfml sdl3 null)
    if(NOT _mcrf_backend STREQUAL MCRF_BACKEND)
        list(FILTER SOURCES EXCLUDE REGEX "/src/backend/${_mcrf_backend}/")
    endif()
endforeach()
if(MCRF_BACKEND STREQUAL "sdl3")
    # The web shim is the sfml backend's (#731 section 3). src/platform/GLContext.cpp (B2) is
    # every GL backend's: it needs only the context the device makes.
    list(FILTER SOURCES EXCLUDE REGEX "/src/platform/SDL2[^/]*\\.cpp$")
endif()

if(MCRF_BACKEND STREQUAL "sfml" AND NOT MCRF_SDL2)
    # Add GLAD for OpenGL function loading (needed for 3D rendering on SFML)
    list(APPEND SOURCES "${CMAKE_SOURCE_DIR}/src/3d/glad.c")
endif()
if(MCRF_BACKEND STREQUAL "sdl3" AND NOT EMSCRIPTEN)
    # The GL 3.3 core + GLES 3.0 loader (src/3d/GL.h, backend/sdl3/Sdl3GL.h), desktop only: the
    # web links WebGL 2 directly through Emscripten's <GLES3/gl3.h> (#731 B7).
    list(APPEND SOURCES "${CMAKE_SOURCE_DIR}/src/3d/glad.c")
endif()

# Find OpenGL (3D rendering via GLAD, and SFML) - not needed by the null backend
# SDL2 builds handle OpenGL ES 2 differently (via SDL2 or Emscripten)
if(MCRF_BACKEND STREQUAL "sfml" AND NOT MCRF_SDL2)
    if(MCRF_CROSS_WINDOWS)
        # For cross-compilation, OpenGL is provided by MinGW
        set(OPENGL_LIBRARIES opengl32)
    else()
        find_package(OpenGL REQUIRED)
        set(OPENGL_LIBRARIES OpenGL::GL)
    endif()
endif()

# Create a list of libraries to link against
if(EMSCRIPTEN)
    # Emscripten build: link against WASM-compiled Python and libtcod
    set(PYTHON_WASM_BUILD "${CMAKE_SOURCE_DIR}/deps/cpython/cross-build/wasm32-emscripten/build/python")
    set(PYTHON_WASM_PREFIX "${CMAKE_SOURCE_DIR}/deps/cpython/cross-build/wasm32-emscripten/prefix")
    set(LIBTCOD_WASM_BUILD "${CMAKE_SOURCE_DIR}/modules/libtcod-headless/build-emscripten")
    # Collect HACL crypto object files (not included in libpython${MCRF_PYTHON_VERSION}.a)
    file(GLOB PYTHON_HACL_OBJECTS "${PYTHON_WASM_BUILD}/Modules/_hacl/*.o")
    # The glob runs at configure time: configured before `make python-wasm` finished, it
    # matches nothing, and hashlib's hash objects silently go missing from the link (#512).
    if(NOT EXISTS "${PYTHON_WASM_BUILD}/libpython${MCRF_PYTHON_VERSION}.a" OR NOT PYTHON_HACL_OBJECTS)
        message(FATAL_ERROR "The WebAssembly CPython build is missing or incomplete "
            "(${PYTHON_WASM_BUILD}: need libpython${MCRF_PYTHON_VERSION}.a and Modules/_hacl/*.o). "
            "Run `make python-wasm` (or tools/build_deps_wasm.sh) first, then configure again.")
    endif()
    set(LINK_LIBS
        ${PYTHON_WASM_BUILD}/libpython${MCRF_PYTHON_VERSION}.a
        ${PYTHON_HACL_OBJECTS}
        ${PYTHON_WASM_BUILD}/Modules/expat/libexpat.a
        ${PYTHON_WASM_PREFIX}/lib/libmpdec.a
        ${PYTHON_WASM_PREFIX}/lib/libffi.a
        ${LIBTCOD_WASM_BUILD}/libtcod.a
        ${LIBTCOD_WASM_BUILD}/_deps/lodepng-c-build/liblodepng-c.a
        ${LIBTCOD_WASM_BUILD}/_deps/utf8proc-build/libutf8proc.a)
    include_directories(${CMAKE_SOURCE_DIR}/deps/platform/linux)  # Use Linux platform stubs for now
    message(STATUS "Linking Emscripten Python: ${PYTHON_WASM_BUILD}/libpython${MCRF_PYTHON_VERSION}.a")
    message(STATUS "Linking Emscripten libtcod: ${LIBTCOD_WASM_BUILD}/libtcod.a")
    if(MCRF_BACKEND STREQUAL "sdl3")
        # Static SDL3 + SDL3_mixer from tools/build_deps_wasm.sh. Through their CMake package
        # files, which carry the link options SDL's Emscripten port needs.
        set(MCRF_WASM_SDL3_PREFIX "${CMAKE_SOURCE_DIR}/__lib_wasm/sdl3")
        if(NOT EXISTS "${MCRF_WASM_SDL3_PREFIX}/lib/libSDL3.a" OR
           NOT EXISTS "${MCRF_WASM_SDL3_PREFIX}/lib/libSDL3_mixer.a")
            message(FATAL_ERROR "SDL3 for the web is not built (${MCRF_WASM_SDL3_PREFIX}). "
                "Run tools/build_deps_wasm.sh, then configure again.")
        endif()
        # By directory: Emscripten's toolchain re-roots package searches into its sysroot.
        set(SDL3_DIR "${MCRF_WASM_SDL3_PREFIX}/lib/cmake/SDL3")
        set(SDL3_mixer_DIR "${MCRF_WASM_SDL3_PREFIX}/lib/cmake/SDL3_mixer")
        find_package(SDL3 CONFIG REQUIRED)
        find_package(SDL3_mixer CONFIG REQUIRED)
        list(APPEND LINK_LIBS SDL3_mixer::SDL3_mixer-static SDL3::SDL3-static)
    endif()
elseif(MCRF_BACKEND STREQUAL "sdl3" AND MCRF_CROSS_WINDOWS)
    # SDL3.dll + SDL3_mixer.dll from tools/build_deps_windows.sh (#731); no SFML, no OpenAL.
    set(MCRF_WIN_SDL3_DIR "${CMAKE_SOURCE_DIR}/__lib_windows/sdl3")
    if(NOT EXISTS "${MCRF_WIN_SDL3_DIR}/bin/SDL3.dll" OR NOT EXISTS "${MCRF_WIN_SDL3_DIR}/bin/SDL3_mixer.dll")
        message(FATAL_ERROR "SDL3 for Windows is not built (${MCRF_WIN_SDL3_DIR}). "
            "Run tools/build_deps_windows.sh (`make deps-windows`), then configure again.")
    endif()
    set(MCRF_WIN_FREETYPE_DIR "${CMAKE_SOURCE_DIR}/__lib_windows/freetype")
    if(NOT EXISTS "${MCRF_WIN_FREETYPE_DIR}/lib/libfreetype.a")
        message(FATAL_ERROR "FreeType for Windows is not built (${MCRF_WIN_FREETYPE_DIR}). "
            "Run tools/build_deps_windows.sh (`make deps-windows`), then configure again.")
    endif()
    set(LINK_LIBS
        "${MCRF_WIN_SDL3_DIR}/lib/libSDL3_mixer.dll.a"
        "${MCRF_WIN_SDL3_DIR}/lib/libSDL3.dll.a"
        libtcod
        python${MCRF_PYTHON_NODOT}
        "${MCRF_WIN_FREETYPE_DIR}/lib/libfreetype.a"
        ws2_32 ole32 oleaut32 uuid imm32 version winmm gdi32)
    include_directories(SYSTEM "${MCRF_WIN_FREETYPE_DIR}/include/freetype2")
    include_directories(${CMAKE_SOURCE_DIR}/deps/platform/windows)
    link_directories(${CMAKE_SOURCE_DIR}/__lib_windows/libtcod/lib)
    link_directories(${CMAKE_SOURCE_DIR}/__lib_windows)
elseif(MCRF_BACKEND STREQUAL "sdl3")
    # Linux. libSDL3 and libSDL3_mixer are in __lib/ (tools/build_deps.sh); their headers are
    # the submodules' (deps/SDL3, deps/SDL3_mixer). SDL opens X11/Wayland, GL and the audio
    # servers itself with dlopen, so they are not linked. X11 is, for now: mcrf::display_available()
    # still probes the display as the SFML build does (src/Display.cpp); the device step (B4)
    # decides what the sdl3 build probes instead.
    foreach(_mcrf_sdl_lib libSDL3.so.0 libSDL3_mixer.so.0)
        if(NOT EXISTS "${CMAKE_SOURCE_DIR}/__lib/${_mcrf_sdl_lib}")
            message(FATAL_ERROR "__lib/${_mcrf_sdl_lib} not found. Run tools/build_deps.sh "
                "(`make deps`), then configure again.")
        endif()
    endforeach()
    set(LINK_LIBS
        SDL3_mixer
        SDL3
        tcod
        ${PYTHON_LIB}
        m dl util pthread
        X11)
    find_package(Freetype REQUIRED)
    list(APPEND LINK_LIBS Freetype::Freetype)
    include_directories(${CMAKE_SOURCE_DIR}/deps/platform/linux)
    if(MCRF_DEBUG_PYTHON OR MCRF_FREE_THREADED_PYTHON)
        link_directories(${MCRF_PYTHON_LIB_DIR})
    endif()
    link_directories(${CMAKE_SOURCE_DIR}/__lib)
elseif(MCRF_SDL2)
    # SDL2 build (non-Emscripten): link against SDL2 and system libraries
    # Note: For desktop SDL2 builds in the future
    find_package(SDL2 REQUIRED)
    find_package(OpenGL REQUIRED)
    set(LINK_LIBS
        SDL2::SDL2
        OpenGL::GL
        tcod
        python${MCRF_PYTHON_VERSION}
        m dl util pthread)
    include_directories(${CMAKE_SOURCE_DIR}/deps/platform/linux)
    link_directories(${CMAKE_SOURCE_DIR}/__lib)
    message(STATUS "Building with SDL2 backend (desktop)")
elseif(MCRF_BACKEND STREQUAL "null")
    # The null backend (Linux, validated above): no SFML, no OpenGL, no X11. FreeType stays:
    # the engine's text (src/render/text/) lays out and measures with it, no GPU needed.
    set(LINK_LIBS
        tcod
        ${PYTHON_LIB}
        m dl util pthread)
    find_package(Freetype REQUIRED)
    list(APPEND LINK_LIBS Freetype::Freetype)
    include_directories(${CMAKE_SOURCE_DIR}/deps/platform/linux)
    if(MCRF_DEBUG_PYTHON OR MCRF_FREE_THREADED_PYTHON)
        link_directories(${MCRF_PYTHON_LIB_DIR})
    endif()
    link_directories(${CMAKE_SOURCE_DIR}/__lib)
elseif(MCRF_CROSS_WINDOWS)
    # MinGW cross-compilation: use full library names
    set(LINK_LIBS
        sfml-graphics
        sfml-window
        sfml-system
        sfml-audio
        libtcod
        python${MCRF_PYTHON_NODOT}
        ${OPENGL_LIBRARIES})

    # #755 S7: the engine's text (src/render/text/: glyphs, outlines through FT_Stroker),
    # Caption metrics (#478) and Texture.from_font read the font with FreeType. Link the
    # static FreeType tools/build_deps_windows.sh builds from modules/freetype, the one
    # sfml-graphics-2.dll is linked with too (#566: not SFML's extlibs/ 2.5.5). By full
    # path, so that no other libfreetype.a on a link directory can be picked up.
    set(MCRF_WIN_FREETYPE_DIR "${CMAKE_SOURCE_DIR}/__lib_windows/freetype")
    if(NOT EXISTS "${MCRF_WIN_FREETYPE_DIR}/lib/libfreetype.a")
        message(FATAL_ERROR "FreeType for Windows is not built (${MCRF_WIN_FREETYPE_DIR}). "
            "Run tools/build_deps_windows.sh (`make deps-windows`), then configure again.")
    endif()
    list(APPEND LINK_LIBS "${MCRF_WIN_FREETYPE_DIR}/lib/libfreetype.a")
    include_directories(SYSTEM "${MCRF_WIN_FREETYPE_DIR}/include/freetype2")

    # Add Windows system libraries needed by SFML and MinGW
    list(APPEND LINK_LIBS
        winmm      # Windows multimedia (for audio)
        gdi32      # Graphics Device Interface
        ws2_32     # Winsock (networking, used by some deps)
        ole32      # OLE support
        oleaut32   # OLE automation
        uuid       # UUID library
        comdlg32   # Common dialogs
        imm32      # Input Method Manager
        version    # Version info
    )

    include_directories(${CMAKE_SOURCE_DIR}/deps/platform/windows)

    # Link directories for cross-compiled Windows libs
    link_directories(${CMAKE_SOURCE_DIR}/__lib_windows/sfml/lib)
    link_directories(${CMAKE_SOURCE_DIR}/__lib_windows/libtcod/lib)
    link_directories(${CMAKE_SOURCE_DIR}/__lib_windows)
elseif(WIN32)
    # Native Windows build (MSVC)
    set(LINK_LIBS
        sfml-graphics
        sfml-window
        sfml-system
        sfml-audio
        tcod
        python${MCRF_PYTHON_NODOT}
        freetype   # #478, #755 S7: the engine's text (see the MinGW branch)
        ${OPENGL_LIBRARIES})
    include_directories(${CMAKE_SOURCE_DIR}/deps/platform/windows)
    include_directories(SYSTEM ${CMAKE_SOURCE_DIR}/modules/SFML/extlibs/headers/freetype2)
    link_directories(${CMAKE_SOURCE_DIR}/__lib)
else()
    # Unix/Linux build
    # PYTHON_LIB (python3.X + t/d abiflags) is set near the top
    set(LINK_LIBS
        sfml-graphics
        sfml-window
        sfml-system
        sfml-audio
        tcod
        ${PYTHON_LIB}
        m dl util pthread
        X11   # mcrf::display_available() probes the display SFML would open (#451)
        ${OPENGL_LIBRARIES})
    # #755 S7: the engine's text (src/render/text/) and Caption metrics (#478) read the font
    # with FreeType, the library sfml-graphics already loads. No new runtime dependency.
    find_package(Freetype REQUIRED)
    list(APPEND LINK_LIBS Freetype::Freetype)
    include_directories(${CMAKE_SOURCE_DIR}/deps/platform/linux)
    if(MCRF_DEBUG_PYTHON OR MCRF_FREE_THREADED_PYTHON)
        link_directories(${MCRF_PYTHON_LIB_DIR})
    endif()
    link_directories(${CMAKE_SOURCE_DIR}/__lib)
endif()

# libghostty-vt (#550): the terminal emulator core, linked STATICALLY (nothing extra to ship,
# and one archive serves the Release, debug and sanitizer builds). Built by Zig from
# modules/ghostty by tools/build_libghostty.sh, which build_deps*.sh run.
if(EMSCRIPTEN)
    set(_mcrf_vt_dir "${CMAKE_SOURCE_DIR}/__lib_wasm/ghostty-vt")
    set(_mcrf_vt_name "libghostty-vt.a")
    set(_mcrf_vt_script "build_deps_wasm.sh")
elseif(MCRF_CROSS_WINDOWS)
    set(_mcrf_vt_dir "${CMAKE_SOURCE_DIR}/__lib_windows/ghostty-vt")
    set(_mcrf_vt_name "ghostty-vt-static.lib")
    set(_mcrf_vt_script "build_deps_windows.sh")
elseif(WIN32)
    message(FATAL_ERROR "libghostty-vt is only supported on Windows through the MinGW cross-build "
        "(`make windows` on Linux). A native MSVC build does not link it.")
else()
    set(_mcrf_vt_dir "${CMAKE_SOURCE_DIR}/__lib_static/ghostty-vt")
    set(_mcrf_vt_name "libghostty-vt.a")
    set(_mcrf_vt_script "build_deps.sh")
endif()
set(MCRF_GHOSTTY_VT_LIB "${_mcrf_vt_dir}/lib/${_mcrf_vt_name}")
if(NOT EXISTS "${MCRF_GHOSTTY_VT_LIB}")
    message(FATAL_ERROR "libghostty-vt is not built (${MCRF_GHOSTTY_VT_LIB}). "
        "Run tools/${_mcrf_vt_script} (`make deps` on Linux), then configure again.")
endif()
include_directories(SYSTEM "${_mcrf_vt_dir}/include")
add_compile_definitions(GHOSTTY_STATIC)
list(APPEND LINK_LIBS "${MCRF_GHOSTTY_VT_LIB}")
if(MCRF_CROSS_WINDOWS)
    # Zig's standard library calls ntdll directly (NtCreateFile, RtlWaitOnAddress, ...);
    # it must follow the archive on the link line.
    list(APPEND LINK_LIBS ntdll)
endif()
message(STATUS "Linking libghostty-vt: ${MCRF_GHOSTTY_VT_LIB}")

# Define the executable target before linking libraries
add_executable(mcrogueface ${SOURCES})

# Define NO_SDL for libtcod-headless headers (excludes SDL-dependent code)
# We ALWAYS need this because libtcod headers expect SDL3, not SDL2
# Our SDL2 backend is separate from libtcod's SDL3 renderer
target_compile_definitions(mcrogueface PRIVATE NO_SDL)
if(MCRF_TEST_HOOKS)
    message(STATUS "MCRF_TEST_HOOKS=ON: building the _mcrf_testhooks module (tests only)")
    target_compile_definitions(mcrogueface PRIVATE MCRF_TEST_HOOKS)
endif()

# Sanitizer instrumentation — applied to mcrogueface target only (not imported libs)
if(MCRF_SANITIZE_ADDRESS)
    message(STATUS "AddressSanitizer enabled")
    target_compile_options(mcrogueface PRIVATE
        -fsanitize=address -fno-omit-frame-pointer -g -O1)
    target_link_options(mcrogueface PRIVATE
        -fsanitize=address)
endif()

if(MCRF_SANITIZE_UNDEFINED)
    message(STATUS "UndefinedBehaviorSanitizer enabled")
    # -fno-sanitize=function is Clang-only; -fno-sanitize=vptr avoids CPython false positives
    if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        set(UBSAN_EXCLUSIONS -fno-sanitize=function,vptr)
    else()
        set(UBSAN_EXCLUSIONS -fno-sanitize=vptr)
    endif()
    target_compile_options(mcrogueface PRIVATE
        -fsanitize=undefined ${UBSAN_EXCLUSIONS} -g -O1)
    target_link_options(mcrogueface PRIVATE
        -fsanitize=undefined ${UBSAN_EXCLUSIONS})
endif()

if(MCRF_SANITIZE_THREAD)
    message(STATUS "ThreadSanitizer enabled")
    target_compile_options(mcrogueface PRIVATE
        -fsanitize=thread -g -O1)
    target_link_options(mcrogueface PRIVATE
        -fsanitize=thread)
endif()

# Frame pointers (#421, PEP 831). The embedded CPython 3.15 already builds with
# them; a frame-pointer unwinder (perf --call-graph fp, eBPF, -Xperf trampolines)
# stops at the first function that omits one, so the engine must keep the chain
# too or every Python callback stack is cut off at the C++ dispatcher. Measured
# cost and opt-out: docs/profiling.md. Not applicable to wasm (no native stack)
# or MSVC (x64 unwinds from .pdata).
# Profiling instrumentation (#345): MCRF_PROFILE forces the chain on; -O2/-g come
# from the RelWithDebInfo build type. Binary is NOT stripped.
if(MCRF_PROFILE)
    set(MCRF_FRAME_POINTERS ON)
endif()
if(MCRF_FRAME_POINTERS AND NOT EMSCRIPTEN AND NOT MSVC)
    message(STATUS "Frame pointers retained (-fno-omit-frame-pointer -mno-omit-leaf-frame-pointer)")
    target_compile_options(mcrogueface PRIVATE
        -fno-omit-frame-pointer -mno-omit-leaf-frame-pointer)
endif()

# The engine's assets: one list (cmake/engine_assets.txt), used by every copy below (#717).
include(${CMAKE_SOURCE_DIR}/cmake/EngineAssets.cmake)
include(${CMAKE_SOURCE_DIR}/cmake/CookbookRecipes.cmake)

if(MCRF_FUZZER)
    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        message(FATAL_ERROR "MCRF_FUZZER=ON requires Clang. Invoke with CC=clang-18 CXX=clang++-18.")
    endif()
    message(STATUS "Building mcrfpy_fuzz harness (libFuzzer + ASan + UBSan)")

    set(MCRF_FUZZ_SOURCES ${SOURCES})
    list(REMOVE_ITEM MCRF_FUZZ_SOURCES ${CMAKE_SOURCE_DIR}/src/main.cpp)
    list(APPEND MCRF_FUZZ_SOURCES ${CMAKE_SOURCE_DIR}/tests/fuzz/fuzz_common.cpp)

    add_executable(mcrfpy_fuzz ${MCRF_FUZZ_SOURCES})
    target_compile_definitions(mcrfpy_fuzz PRIVATE NO_SDL MCRF_FUZZ_HARNESS)
    if(MCRF_DEBUG_PYTHON)
        target_compile_definitions(mcrfpy_fuzz PRIVATE Py_DEBUG)
    endif()
    if(MCRF_FREE_THREADED_PYTHON)
        target_compile_definitions(mcrfpy_fuzz PRIVATE Py_GIL_DISABLED)
    endif()
    if(MCRF_BACKEND STREQUAL "null")
        target_compile_definitions(mcrfpy_fuzz PRIVATE MCRF_BACKEND_NULL)
    endif()
    if(MCRF_BACKEND STREQUAL "sdl3")
        target_compile_definitions(mcrfpy_fuzz PRIVATE MCRF_BACKEND_SDL3)
    endif()
    if(MCRF_SDL2)
        target_compile_definitions(mcrfpy_fuzz PRIVATE MCRF_SDL2)
    endif()
    target_include_directories(mcrfpy_fuzz PRIVATE
        ${CMAKE_SOURCE_DIR}/src
        ${CMAKE_SOURCE_DIR}/tests/fuzz)
    target_compile_options(mcrfpy_fuzz PRIVATE
        -fsanitize=fuzzer-no-link,address,undefined
        -fno-sanitize=function,vptr
        -fno-omit-frame-pointer -g -O1)
    target_link_options(mcrfpy_fuzz PRIVATE
        -fsanitize=fuzzer,address,undefined
        -fno-sanitize=function,vptr)
    target_link_libraries(mcrfpy_fuzz ${LINK_LIBS})

    # Copy Python runtime + assets next to mcrfpy_fuzz so the embedded
    # interpreter finds the stdlib and default_font/default_texture load.
    mcrf_engine_assets_commands(MCRF_FUZZ_ASSET_COMMANDS $<TARGET_FILE_DIR:mcrfpy_fuzz>)
    add_custom_command(TARGET mcrfpy_fuzz POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${CMAKE_SOURCE_DIR}/__lib $<TARGET_FILE_DIR:mcrfpy_fuzz>/lib
        ${MCRF_FUZZ_ASSET_COMMANDS})
    if(NOT MCRF_PYTHON_LIB_DIR STREQUAL "${CMAKE_SOURCE_DIR}/__lib")
        add_custom_command(TARGET mcrfpy_fuzz POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                ${MCRF_PYTHON_LIB_DIR} $<TARGET_FILE_DIR:mcrfpy_fuzz>/lib)
    endif()
    if(MCRF_ASAN_LIB_DIR)
        add_custom_command(TARGET mcrfpy_fuzz POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                ${MCRF_ASAN_LIB_DIR} $<TARGET_FILE_DIR:mcrfpy_fuzz>/lib)
    endif()
endif()

# Enable Py_DEBUG when linking against debug CPython (matches pydebug ABI)
if(MCRF_DEBUG_PYTHON)
    target_compile_definitions(mcrogueface PRIVATE Py_DEBUG)
endif()

# Enable Py_GIL_DISABLED for free-threaded CPython (no-GIL build)
if(MCRF_FREE_THREADED_PYTHON)
    target_compile_definitions(mcrogueface PRIVATE Py_GIL_DISABLED)
endif()

# MCRF_BACKEND_NULL for the null backend (#755): code that would call GL (3D) compiles
# without it, and the X11 display probe is left out
if(MCRF_BACKEND STREQUAL "null")
    target_compile_definitions(mcrogueface PRIVATE MCRF_BACKEND_NULL)
endif()
# MCRF_BACKEND_SDL3 (#731): read only inside src/backend/sdl3/ and the one GL header 3D includes
if(MCRF_BACKEND STREQUAL "sdl3")
    target_compile_definitions(mcrogueface PRIVATE MCRF_BACKEND_SDL3)
endif()

# Define MCRF_SDL2 for SDL2 builds (uses SDL2+OpenGL ES 2 instead of SFML)
if(MCRF_SDL2)
    target_compile_definitions(mcrogueface PRIVATE MCRF_SDL2)
endif()

# Asset/script directories for WASM preloading (game projects override these)
set(MCRF_ASSETS_DIR "${CMAKE_SOURCE_DIR}/assets" CACHE PATH "Assets directory for WASM preloading")
# The engine's own web builds preload the listed assets, file by file (#717); a game project's
# MCRF_ASSETS_DIR is preloaded whole: the directory is the game's, and so is what is in it.
# Compared as resolved paths: a trailing slash, a relative path or a symlink to the engine's
# own assets/ must not take the game branch and preload the whole directory.
get_filename_component(_mcrf_assets_dir_real "${MCRF_ASSETS_DIR}" REALPATH BASE_DIR "${CMAKE_BINARY_DIR}")
get_filename_component(_mcrf_engine_assets_real "${CMAKE_SOURCE_DIR}/assets" REALPATH)
if(_mcrf_assets_dir_real STREQUAL _mcrf_engine_assets_real)
    set(MCRF_ASSET_PRELOADS "")
    foreach(_asset IN LISTS MCRF_ENGINE_ASSETS)
        list(APPEND MCRF_ASSET_PRELOADS
             "--preload-file=${CMAKE_SOURCE_DIR}/assets/${_asset}@/assets/${_asset}")
    endforeach()
else()
    set(MCRF_ASSET_PRELOADS "--preload-file=${MCRF_ASSETS_DIR}@/assets")
    message(STATUS "Web preload: a game's assets directory, whole (${MCRF_ASSETS_DIR})")
endif()
set(MCRF_SCRIPTS_DIR "${CMAKE_SOURCE_DIR}/src/scripts" CACHE PATH "Scripts directory for WASM preloading")
set(MCRF_SCRIPTS_PLAYGROUND_DIR "${CMAKE_SOURCE_DIR}/src/scripts_playground" CACHE PATH "Playground scripts for WASM")
set(MCRF_SCRIPTS_DEMO_DIR "${CMAKE_SOURCE_DIR}/src/scripts_demo" CACHE PATH "Demo scripts for WASM showcase")
# The default game's recipes (#720) are not in src/scripts: they are preloaded from
# tests/snippets, file by file, when the page's /scripts is the engine's own src/scripts (not
# the playground's or the demo's scripts, and not a game project's MCRF_SCRIPTS_DIR).
get_filename_component(_mcrf_scripts_dir_real "${MCRF_SCRIPTS_DIR}" REALPATH)
get_filename_component(_mcrf_engine_scripts_real "${CMAKE_SOURCE_DIR}/src/scripts" REALPATH)
if(MCRF_PLAYGROUND OR MCRF_DEMO OR NOT _mcrf_scripts_dir_real STREQUAL _mcrf_engine_scripts_real)
    set(MCRF_SCRIPT_EXTRA_PRELOADS "")
else()
    set(MCRF_SCRIPT_EXTRA_PRELOADS ${MCRF_COOKBOOK_PRELOADS})
endif()

# Emscripten-specific link options (use ports for zlib, bzip2, sqlite3)
if(EMSCRIPTEN)
    # Base Emscripten options
    set(EMSCRIPTEN_LINK_OPTIONS
        -sUSE_ZLIB=1
        -sUSE_BZIP2=1
        -sUSE_SQLITE3=1
        -sALLOW_MEMORY_GROWTH=1
        -sSTACK_SIZE=2097152
        -sEXPORTED_RUNTIME_METHODS=ccall,cwrap,FS,IDBFS
        # __PyRuntime/__PyEM_EMSCRIPTEN_TRAMPOLINE_OFFSET: libpython's own pre-run JS
        # (Python/emscripten_trampoline.c, 3.15+) reads them; the rest mirror
        # CPython's configure.ac Emscripten LINKFORSHARED export list.
        -sEXPORTED_FUNCTIONS=_main,_run_python_string,_run_python_string_with_output,_reset_python_environment,_notify_canvas_resize,_sync_storage,_Py_Version,__PyRuntime,_PyGILState_GetThisThreadState,__PyEM_EMSCRIPTEN_TRAMPOLINE_OFFSET
        -lidbfs.js
        -sASSERTIONS=2
        -sSTACK_OVERFLOW_CHECK=2
        -fexceptions
        -sNO_DISABLE_EXCEPTION_CATCHING
        # Disable features that require dynamic linking support
        # Undefined symbols are link errors (the default): a missing CPython object must not become a runtime abort (#512)
        -sALLOW_UNIMPLEMENTED_SYSCALLS=1
        # Preload Python stdlib into virtual filesystem at /lib/python${MCRF_PYTHON_VERSION}
        --preload-file=${CMAKE_SOURCE_DIR}/wasm_stdlib/lib@/lib
        # Preload game scripts into /scripts (playground, demo, or full game)
        --preload-file=$<IF:$<BOOL:${MCRF_PLAYGROUND}>,${MCRF_SCRIPTS_PLAYGROUND_DIR},$<IF:$<BOOL:${MCRF_DEMO}>,${MCRF_SCRIPTS_DEMO_DIR},${MCRF_SCRIPTS_DIR}>>@/scripts
        # ...and, for the engine's default game, its cookbook recipes from tests/snippets
        ${MCRF_SCRIPT_EXTRA_PRELOADS}
        # Preload assets (the engine's list, or a game project's directory)
        ${MCRF_ASSET_PRELOADS}
        # Use custom HTML shell - game shell (fullscreen) or playground shell (REPL)
        --shell-file=${CMAKE_SOURCE_DIR}/src/$<IF:$<BOOL:${MCRF_GAME_SHELL}>,shell_game.html,shell.html>
    )

    # Add SDL2 options if using SDL2 backend
    if(MCRF_SDL2)
        list(APPEND EMSCRIPTEN_LINK_OPTIONS
            -sUSE_SDL=2
            -sUSE_SDL_MIXER=2
            -sFULL_ES2=1
            -sMIN_WEBGL_VERSION=2
            -sMAX_WEBGL_VERSION=2
            -sUSE_FREETYPE=1
        )
        # SDL2, SDL2_mixer, and FreeType flags are also needed at compile time for headers
        target_compile_options(mcrogueface PRIVATE
            -sUSE_SDL=2
            -sUSE_SDL_MIXER=2
            -sUSE_FREETYPE=1
        )
        message(STATUS "Emscripten SDL2 options enabled: -sUSE_SDL=2 -sUSE_SDL_MIXER=2 -sFULL_ES2=1 -sUSE_FREETYPE=1")
    endif()
    # The sdl3 backend: SDL3 and SDL3_mixer are ours (linked above, not Emscripten's ports),
    # WebGL2 only; FreeType is still Emscripten's port (#731 section 2.4).
    if(MCRF_BACKEND STREQUAL "sdl3")
        list(APPEND EMSCRIPTEN_LINK_OPTIONS
            -sMIN_WEBGL_VERSION=2
            -sMAX_WEBGL_VERSION=2
            -sUSE_FREETYPE=1
        )
        target_compile_options(mcrogueface PRIVATE -sUSE_FREETYPE=1)
    endif()

    # WASM debug builds: DWARF symbols, source maps, symbol map for stack traces
    if(MCRF_WASM_DEBUG)
        list(APPEND EMSCRIPTEN_LINK_OPTIONS
            -g4
            -gsource-map
            --emit-symbol-map
        )
        target_compile_options(mcrogueface PRIVATE -g4)
        message(STATUS "Emscripten debug enabled: DWARF (-g4), source maps, symbol map")
    endif()

    target_link_options(mcrogueface PRIVATE ${EMSCRIPTEN_LINK_OPTIONS})
    # The linker's map: every input (static library member, object, Emscripten port and system
    # library) that put code or data into mcrogueface.wasm. A .wasm keeps no names of what it
    # was linked from, so this is how the licence gate (tools/license_notices.py, web-build)
    # knows what a web package contains. Written beside the output; not shipped.
    target_link_options(mcrogueface PRIVATE "LINKER:--Map=${CMAKE_CURRENT_BINARY_DIR}/mcrogueface.linkmap")
    # C++ exceptions are caught in the engine on purpose (render::DeviceError and ShaderError
    # becoming Python exceptions, runOnDeviceThread's hand-back, the parsers). Emscripten
    # compiles every catch to nothing unless -fexceptions is given at COMPILE time too: with it
    # on the link line only, a thrown exception went past every catch to JavaScript (#769).
    target_compile_options(mcrogueface PRIVATE -fexceptions)

    # Output as HTML to use the shell file
    set_target_properties(mcrogueface PROPERTIES SUFFIX ".html")

    # Set Python home for the embedded interpreter
    target_compile_definitions(mcrogueface PRIVATE
        MCRF_WASM_PYTHON_HOME="/lib/python${MCRF_PYTHON_VERSION}"
    )
endif()

# On Windows, define Py_ENABLE_SHARED for proper Python DLL imports
# Py_PYCONFIG_H prevents Include/pyconfig.h (Linux config) from being included
# (PC/pyconfig.h already defines HAVE_DECLSPEC_DLL and MS_WINDOWS)
if(WIN32 OR MCRF_CROSS_WINDOWS)
    target_compile_definitions(mcrogueface PRIVATE Py_ENABLE_SHARED Py_PYCONFIG_H)
endif()

# On Windows, set subsystem to WINDOWS to hide console (release builds only)
# Use -DMCRF_WINDOWS_CONSOLE=ON for debug builds with console output
option(MCRF_WINDOWS_CONSOLE "Keep console window visible for debugging" OFF)

if(WIN32 AND NOT MCRF_CROSS_WINDOWS)
    # MSVC-specific flags
    if(NOT MCRF_WINDOWS_CONSOLE)
        set_target_properties(mcrogueface PROPERTIES
            WIN32_EXECUTABLE TRUE
            LINK_FLAGS "/SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup")
    endif()
elseif(MCRF_CROSS_WINDOWS)
    # MinGW cross-compilation
    if(NOT MCRF_WINDOWS_CONSOLE)
        # Release: use -mwindows to hide console
        set_target_properties(mcrogueface PROPERTIES
            WIN32_EXECUTABLE TRUE
            LINK_FLAGS "-mwindows")
    else()
        # Debug: keep console for stdout/stderr output
        message(STATUS "Windows console enabled for debugging")
    endif()
endif()

# Now the linker will find the libraries in the specified directory
target_link_libraries(mcrogueface ${LINK_LIBS})

# The engine's assets next to the executable: exactly the files cmake/engine_assets.txt lists
# (#717). assets/ is replaced, not merged, on every build (a target of its own, like
# mcrf_scripts below), so a build directory never keeps a file an earlier build copied, and
# packaging (which takes <build>/assets) cannot ship one.
mcrf_engine_assets_commands(MCRF_ASSET_COMMANDS $<TARGET_FILE_DIR:mcrogueface>)
add_custom_target(mcrf_assets ALL ${MCRF_ASSET_COMMANDS}
    COMMENT "Replacing assets/ with the files in cmake/engine_assets.txt (and writing engine_assets.txt)")

# The game scripts (src/scripts) next to the executable. scripts/ is replaced, not merged:
# copy_directory never deletes, so a module removed from src/scripts stayed in an existing
# build and went into packages (the Crypt of Sokoban modules, after #703). A target of its
# own, like mcrf_pylib, so an edit to src/scripts reaches the build on every build, not
# only when the binary relinks. Web builds preload src/scripts itself (MCRF_SCRIPTS_DIR).
# The cookbook launcher's recipes (#720) are then copied in from tests/snippets, the files
# src/scripts/cookbook/manifest.txt lists and no others (cmake/CookbookRecipes.cmake).
mcrf_cookbook_recipe_commands(MCRF_RECIPE_COMMANDS $<TARGET_FILE_DIR:mcrogueface>/scripts)
add_custom_target(mcrf_scripts ALL
    COMMAND ${CMAKE_COMMAND} -E remove_directory $<TARGET_FILE_DIR:mcrogueface>/scripts
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_SOURCE_DIR}/src/scripts $<TARGET_FILE_DIR:mcrogueface>/scripts
    ${MCRF_RECIPE_COMMANDS}
    COMMENT "Replacing scripts/ with src/scripts and the cookbook recipes from tests/snippets")

# Copy runtime libs + Python stdlib next to the executable ($ORIGIN/lib).
# A non-default CPython variant (__lib_ft / __lib_debug / __lib_tsan) is overlaid
# on __lib: its libpython3.X{t,d,td} and cpython-3XX{t,d,td} extension modules
# have ABI-tagged names that don't collide. An instrumented libtcod from
# tools/build_debug_libs.sh (__lib_asan/, __lib_fuzz/ or __lib_tsan/) replaces the plain one.
# lib/ is replaced, not merged: copy_directory never deletes, so modules and libraries
# from an older Python stayed importable in the build and went into packages (#420).
# A web build has no use for it: its stdlib is wasm_stdlib/, preloaded into the .data
# file, and a web-only checkout has no __lib/ (it never runs `make deps`).
if(NOT EMSCRIPTEN)
    add_custom_command(TARGET mcrogueface POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E remove_directory $<TARGET_FILE_DIR:mcrogueface>/lib
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${CMAKE_SOURCE_DIR}/__lib $<TARGET_FILE_DIR:mcrogueface>/lib)
endif()
if(NOT EMSCRIPTEN AND NOT MCRF_PYTHON_LIB_DIR STREQUAL "${CMAKE_SOURCE_DIR}/__lib")
    add_custom_command(TARGET mcrogueface POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${MCRF_PYTHON_LIB_DIR} $<TARGET_FILE_DIR:mcrogueface>/lib)
endif()
if(MCRF_ASAN_LIB_DIR)
    add_custom_command(TARGET mcrogueface POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${MCRF_ASAN_LIB_DIR} $<TARGET_FILE_DIR:mcrogueface>/lib)
endif()

# Python modules that ship with the engine (mcrf_project, #420), on every platform's
# sys.path via lib/Python/Lib, and so in every package. A target of its own so that it
# runs on every build, not only when the binary relinks, and after lib/ is refreshed.
add_custom_target(mcrf_pylib ALL
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_SOURCE_DIR}/src/pylib $<TARGET_FILE_DIR:mcrogueface>/lib/Python/Lib
    COMMENT "Copying engine Python modules (src/pylib)")
add_dependencies(mcrf_pylib mcrogueface)

# The license notices beside the executable, where packaging takes them from
# (mcrf_project/runtime.py, PLATFORM_NOTICES): every package, engine release or game, web
# included, ships them at its root. A target of its own so an edit reaches the build without
# a relink.
# Windows adds python.org's notice for its embeddable CPython (Microsoft runtime terms and
# the libraries that build bundles), as PYTHON-LICENSE.txt.
set(MCRF_NOTICE_COMMANDS
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${CMAKE_SOURCE_DIR}/LICENSE.md ${CMAKE_SOURCE_DIR}/THIRD_PARTY_LICENSES.md
        $<TARGET_FILE_DIR:mcrogueface>)
if(MCRF_CROSS_WINDOWS)
    list(APPEND MCRF_NOTICE_COMMANDS
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${CMAKE_SOURCE_DIR}/__lib_windows/LICENSE.txt
            $<TARGET_FILE_DIR:mcrogueface>/PYTHON-LICENSE.txt)
endif()
add_custom_target(mcrf_notices ALL ${MCRF_NOTICE_COMMANDS}
    COMMENT "Copying license notices beside the executable")
add_dependencies(mcrf_notices mcrogueface)

# On Windows, copy DLLs to executable directory
if(MCRF_CROSS_WINDOWS)
    # Cross-compilation: copy DLLs from __lib_windows
    if(MCRF_BACKEND STREQUAL "sdl3")
        set(_mcrf_win_backend_bin ${CMAKE_SOURCE_DIR}/__lib_windows/sdl3/bin)
    else()
        set(_mcrf_win_backend_bin ${CMAKE_SOURCE_DIR}/__lib_windows/sfml/bin)
    endif()
    add_custom_command(TARGET mcrogueface POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${_mcrf_win_backend_bin} $<TARGET_FILE_DIR:mcrogueface>
        COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_SOURCE_DIR}/__lib_windows/libtcod/bin $<TARGET_FILE_DIR:mcrogueface>
        COMMAND ${CMAKE_COMMAND} -E copy
        ${CMAKE_SOURCE_DIR}/__lib_windows/python${MCRF_PYTHON_NODOT}.dll $<TARGET_FILE_DIR:mcrogueface>
        COMMAND ${CMAKE_COMMAND} -E copy
        ${CMAKE_SOURCE_DIR}/__lib_windows/python3.dll $<TARGET_FILE_DIR:mcrogueface>
        COMMAND ${CMAKE_COMMAND} -E copy
        ${CMAKE_SOURCE_DIR}/__lib_windows/vcruntime140.dll $<TARGET_FILE_DIR:mcrogueface>
        COMMAND ${CMAKE_COMMAND} -E copy
        ${CMAKE_SOURCE_DIR}/__lib_windows/vcruntime140_1.dll $<TARGET_FILE_DIR:mcrogueface>
        COMMAND ${CMAKE_COMMAND} -E copy
        /usr/x86_64-w64-mingw32/lib/libwinpthread-1.dll $<TARGET_FILE_DIR:mcrogueface>
        COMMAND ${CMAKE_COMMAND} -E echo "Copied Windows DLLs to executable directory")

    # Copy Python standard library zip
    add_custom_command(TARGET mcrogueface POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy
        ${CMAKE_SOURCE_DIR}/__lib_windows/python${MCRF_PYTHON_NODOT}.zip $<TARGET_FILE_DIR:mcrogueface>
        COMMAND ${CMAKE_COMMAND} -E echo "Copied Python stdlib")

    # Extension modules (_socket, _ssl, _asyncio, _decimal, ...) and the DLLs
    # they import, into lib/Python/DLLs (MCRF_PY_EXT_DIR_W in McRFPy_API.cpp).
    # CPython loads a .pyd's dependencies from the .pyd's own directory.
    file(GLOB MCRF_WINDOWS_PYDS "${CMAKE_SOURCE_DIR}/__lib_windows/*.pyd")
    if(NOT MCRF_WINDOWS_PYDS)
        message(FATAL_ERROR "No *.pyd in __lib_windows/ -- run `make python-windows`")
    endif()
    set(MCRF_WINDOWS_PYD_DEPS)
    foreach(_dll libssl-3.dll libcrypto-3.dll libffi-8.dll sqlite3.dll)
        list(APPEND MCRF_WINDOWS_PYD_DEPS "${CMAKE_SOURCE_DIR}/__lib_windows/${_dll}")
    endforeach()
    add_custom_command(TARGET mcrogueface POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:mcrogueface>/lib/Python/DLLs
        COMMAND ${CMAKE_COMMAND} -E copy ${MCRF_WINDOWS_PYDS} ${MCRF_WINDOWS_PYD_DEPS}
            $<TARGET_FILE_DIR:mcrogueface>/lib/Python/DLLs
        COMMAND ${CMAKE_COMMAND} -E echo "Copied Python extension modules")
elseif(WIN32)
    # Native Windows build: copy DLLs from __lib
    add_custom_command(TARGET mcrogueface POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_SOURCE_DIR}/__lib $<TARGET_FILE_DIR:mcrogueface>
        COMMAND ${CMAKE_COMMAND} -E echo "Copied DLLs to executable directory")
endif()

# rpath for including shared libraries (Linux/Unix only).
# BUILD_WITH_INSTALL_RPATH: nothing is ever `make install`ed -- the build dir
# (and tools/package.sh, which copies it) is the deliverable. Without it, CMake
# bakes the build machine's absolute link dirs (__lib/, sysroots) into RUNPATH,
# so a packaged binary only ran via run.sh's LD_LIBRARY_PATH and, on the build
# machine, silently loaded __lib/ instead of its own lib/. The POST_BUILD steps
# above populate <exe dir>/lib, so $ORIGIN/lib works in the build tree too.
if(NOT WIN32)
    set_target_properties(mcrogueface PROPERTIES
                          INSTALL_RPATH "$ORIGIN/./lib"
                          BUILD_WITH_INSTALL_RPATH ON)
    if(TARGET mcrfpy_fuzz)
        set_target_properties(mcrfpy_fuzz PROPERTIES
                              INSTALL_RPATH "$ORIGIN/./lib"
                              BUILD_WITH_INSTALL_RPATH ON)
    endif()
endif()

