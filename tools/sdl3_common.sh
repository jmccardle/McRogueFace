# shellcheck shell=bash
#
# SDL3 and SDL3_mixer (#731): what build_deps.sh (Linux), build_deps_windows.sh (MinGW) and
# build_deps_wasm.sh (Emscripten) share. Sourced, not run.
#
# Both libraries are built from the pinned submodules (modules/SDL, modules/SDL_mixer; the
# commits are the release tags SDL3_TAG and SDL3_MIXER_TAG name, checked below) on every
# platform. The engine reads their public headers through deps/SDL3 and deps/SDL3_mixer, links
# to the submodules' include directories, the same on every platform.
#
# SDL loads its window-system and audio libraries with dlopen, so a header missing at build
# time does not fail the build: it silently drops a driver. sdl3_assert_config therefore
# checks the generated SDL_build_config.h for exactly the drivers a platform needs, and fails
# otherwise. SDL_mixer is built with its own small decoders only (WAV, dr_flac, dr_mp3,
# stb_vorbis) and every external codec library off; sdl3_assert_mixer_cache checks the
# configured result.

SDL3_TAG="release-3.4.22"
SDL3_MIXER_TAG="release-3.2.6"

# Options for every platform's SDL build. No tests, examples or test library. JACK, sndio and
# OSS are not drivers we promise (and JACK's headers would only add a dlopen nobody uses).
SDL3_CMAKE_COMMON=(
    -DCMAKE_BUILD_TYPE=Release
    -DSDL_TESTS=OFF -DSDL_TEST_LIBRARY=OFF -DSDL_EXAMPLES=OFF
    -DSDL_INSTALL=ON -DSDL_UNINSTALL=OFF
    -DSDL_JACK=OFF -DSDL_SNDIO=OFF -DSDL_OSS=OFF
)

# SDL_mixer: the built-in decoders and nothing that needs a codec library (#731 Q8).
# STRICT: a requested feature that cannot be built fails the configure.
SDL3_MIXER_CMAKE_COMMON=(
    -DCMAKE_BUILD_TYPE=Release
    -DSDLMIXER_VENDORED=OFF -DSDLMIXER_STRICT=ON
    -DSDLMIXER_TESTS=OFF -DSDLMIXER_EXAMPLES=OFF -DSDLMIXER_INSTALL=ON
    -DSDLMIXER_WAVE=ON
    -DSDLMIXER_FLAC=ON -DSDLMIXER_FLAC_DRFLAC=ON -DSDLMIXER_FLAC_LIBFLAC=OFF
    -DSDLMIXER_MP3=ON -DSDLMIXER_MP3_DRMP3=ON -DSDLMIXER_MP3_MPG123=OFF
    -DSDLMIXER_VORBIS_STB=ON -DSDLMIXER_VORBIS_VORBISFILE=OFF -DSDLMIXER_VORBIS_TREMOR=OFF
    -DSDLMIXER_OPUS=OFF -DSDLMIXER_MOD=OFF -DSDLMIXER_MIDI=OFF -DSDLMIXER_GME=OFF
    -DSDLMIXER_WAVPACK=OFF -DSDLMIXER_AIFF=OFF -DSDLMIXER_VOC=OFF -DSDLMIXER_AU=OFF
)

# The CMakeCache values a correct SDL_mixer configure ends with.
SDL3_MIXER_EXPECT=(
    SDLMIXER_WAVE=ON SDLMIXER_FLAC_DRFLAC=ON SDLMIXER_MP3_DRMP3=ON SDLMIXER_VORBIS_STB=ON
    SDLMIXER_FLAC_LIBFLAC=OFF SDLMIXER_MP3_MPG123=OFF SDLMIXER_VORBIS_VORBISFILE=OFF
    SDLMIXER_VORBIS_TREMOR=OFF SDLMIXER_OPUS=OFF SDLMIXER_MOD=OFF SDLMIXER_MIDI=OFF
    SDLMIXER_GME=OFF SDLMIXER_WAVPACK=OFF SDLMIXER_VENDORED=OFF
)

# The decoders a Linux build reports at run time (MIX_GetAudioDecoder), in any order. RAW and
# SINEWAVE are SDL_mixer's own, always present.
SDL3_MIXER_DECODERS="DRFLAC DRMP3 RAW SINEWAVE STBVORBIS WAV"

# The SDL_build_config.h defines each platform needs (the drivers we promise there).
SDL3_FEATURES_LINUX=(
    SDL_VIDEO_DRIVER_X11 SDL_VIDEO_DRIVER_X11_DYNAMIC
    SDL_VIDEO_DRIVER_X11_XINPUT2 SDL_VIDEO_DRIVER_X11_XCURSOR SDL_VIDEO_DRIVER_X11_XRANDR
    SDL_VIDEO_DRIVER_X11_XFIXES
    SDL_VIDEO_DRIVER_WAYLAND SDL_VIDEO_DRIVER_WAYLAND_DYNAMIC
    SDL_VIDEO_OPENGL SDL_VIDEO_OPENGL_GLX SDL_VIDEO_OPENGL_EGL SDL_VIDEO_OPENGL_ES2
    SDL_AUDIO_DRIVER_ALSA SDL_AUDIO_DRIVER_ALSA_DYNAMIC
    SDL_AUDIO_DRIVER_PULSEAUDIO SDL_AUDIO_DRIVER_PULSEAUDIO_DYNAMIC
    SDL_AUDIO_DRIVER_PIPEWIRE SDL_AUDIO_DRIVER_PIPEWIRE_DYNAMIC
    SDL_AUDIO_DRIVER_DUMMY
)
SDL3_FEATURES_WINDOWS=(
    SDL_VIDEO_DRIVER_WINDOWS SDL_VIDEO_OPENGL SDL_VIDEO_OPENGL_WGL
    SDL_AUDIO_DRIVER_WASAPI SDL_AUDIO_DRIVER_DUMMY
)
SDL3_FEATURES_WEB=(
    SDL_VIDEO_DRIVER_EMSCRIPTEN SDL_VIDEO_OPENGL_ES2   # WebGL through Emscripten's own context, no EGL
    SDL_AUDIO_DRIVER_EMSCRIPTEN
)

# Which -dev package provides each Linux feature (for the error message).
sdl3_linux_hint() {
    case "$1" in
        *X11_XINPUT2*) echo "libxi-dev" ;;
        *X11_XCURSOR*) echo "libxcursor-dev" ;;
        *X11_XRANDR*) echo "libxrandr-dev" ;;
        *X11_XFIXES*) echo "libxfixes-dev" ;;
        *X11*) echo "libx11-dev libxext-dev" ;;
        *WAYLAND*) echo "libwayland-dev wayland-protocols libxkbcommon-dev libdecor-0-dev" ;;
        *OPENGL_GLX*|SDL_VIDEO_OPENGL) echo "libgl-dev" ;;
        *OPENGL_E*) echo "libegl-dev" ;;
        *ALSA*) echo "libasound2-dev" ;;
        *PULSEAUDIO*) echo "libpulse-dev" ;;
        *PIPEWIRE*) echo "libpipewire-0.3-dev libspa-0.2-dev" ;;
        *) echo "" ;;
    esac
}

# sdl3_check_pins ROOT: the submodules are at the tags this file names.
sdl3_check_pins() {
    local root="$1" mod tag have want
    for mod in SDL:"$SDL3_TAG" SDL_mixer:"$SDL3_MIXER_TAG"; do
        tag="${mod#*:}"; mod="${mod%%:*}"
        have="$(git -C "$root/modules/$mod" rev-parse HEAD)"
        want="$(git -C "$root/modules/$mod" rev-parse -q --verify "$tag^{commit}" 2>/dev/null || true)"
        if [ -z "$want" ]; then
            # A shallow submodule checkout has no tags: compare with what the tag names upstream.
            want="$(git -C "$root/modules/$mod" ls-remote origin "refs/tags/$tag" | cut -f1)"
        fi
        if [ "$have" != "$want" ]; then
            echo "ERROR: modules/$mod is at $have, but tools/sdl3_common.sh pins $tag ($want)" >&2
            return 1
        fi
    done
}

# sdl3_assert_config CONFIG_H PLATFORM FEATURE...: every FEATURE is defined in SDL's generated
# SDL_build_config.h. PLATFORM (linux, windows, web) chooses the hint printed for a miss.
sdl3_assert_config() {
    local cfg="$1" platform="$2" f missing=() hint
    shift 2
    [ -f "$cfg" ] || { echo "ERROR: $cfg not found (SDL did not configure?)" >&2; return 1; }
    for f in "$@"; do
        grep -Eq "^#define $f( |\$)" "$cfg" || missing+=("$f")
    done
    if [ "${#missing[@]}" -gt 0 ]; then
        echo "ERROR: SDL was configured without features McRogueFace needs on $platform:" >&2
        for f in "${missing[@]}"; do
            hint=""
            [ "$platform" = linux ] && hint="$(sdl3_linux_hint "$f")"
            echo "  $f${hint:+   (install: $hint)}" >&2
        done
        echo "  (from $cfg)" >&2
        return 1
    fi
    echo "SDL features on $platform: ${*}"
}

# sdl3_assert_tray CONFIG_H PLATFORM: SDL's tray is the platform's, not the dummy that fails every
# SDL_CreateTray (#732 S4a: mcrfpy.Tray). SDL falls back to the dummy silently when it builds no
# tray backend (SDL_TRAY=OFF, or a platform it has none for); Linux's needs no -dev package (SDL
# loads AppIndicator and GTK 3 with dlopen when a tray is made), so this catches a configure
# change, not a missing header.
sdl3_assert_tray() {
    local cfg="$1" platform="$2"
    [ -f "$cfg" ] || { echo "ERROR: $cfg not found (SDL did not configure?)" >&2; return 1; }
    if grep -Eq "^#define SDL_TRAY_DUMMY( |\$)" "$cfg"; then
        echo "ERROR: SDL was configured with the dummy tray on $platform (SDL_TRAY_DUMMY):" >&2
        echo "  mcrfpy.Tray needs SDL's $platform tray; do not pass -DSDL_TRAY=OFF" >&2
        echo "  (from $cfg)" >&2
        return 1
    fi
    echo "SDL tray on $platform: the platform's (not SDL_TRAY_DUMMY)"
}

# sdl3_assert_mixer_cache CMAKECACHE: SDL_mixer was configured with exactly the built-in decoders.
sdl3_assert_mixer_cache() {
    local cache="$1" kv k v got bad=0
    for kv in "${SDL3_MIXER_EXPECT[@]}"; do
        k="${kv%%=*}"; v="${kv#*=}"
        got="$(sed -n "s/^$k:BOOL=\(.*\)/\1/p" "$cache")"
        if [ "$got" != "$v" ]; then
            echo "ERROR: SDL_mixer $k is '$got', expected $v ($cache)" >&2
            bad=1
        fi
    done
    return "$bad"
}
