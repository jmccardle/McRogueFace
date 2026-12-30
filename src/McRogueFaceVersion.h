#pragma once

// McRogueFace version string (#164)
#define MCRFPY_VERSION "0.7.1-dev"

// #718: the version as an engine binary carries it, so that mcrf_project can read the version
// of an engine it cannot run (a Windows build, on Linux). Compiled in once, by McRFPy_API.cpp;
// read by src/pylib/mcrf_project/version.py (BINARY_MARKER: keep the two in step).
#define MCRF_VERSION_MARKER "MCRF_ENGINE_VERSION="
