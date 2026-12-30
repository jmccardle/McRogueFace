#pragma once
// #755 S12: the build lacks a capability (plan-755 §2.10, the fallback principle).
//
//   * A capability absent from a build degrades where the work can still be done another way
//     (or is a no-op by nature, such as sound with no audio device), warns once, and is
//     queryable: the render device's Caps (render/RenderTypes.h) says what it has, and
//     mcrfpy.capabilities (Capabilities.h, #732) says it to Python.
//   * An explicit request that cannot be met, or an operation that failed, raises.
//
// warnOnce() is the one warning: the first call for a capability prints it to stderr, later
// calls for the same capability print nothing.

#include <string_view>

namespace mcrf {

// "[McRogueFace] Warning: this build has no <capability>: <what>", once per capability.
// Callable from any thread.
void warnOnce(std::string_view capability, std::string_view what);

// "[McRogueFace] Warning: <message>", once per key: for a problem found where nothing can
// raise (a draw), not a missing capability (#742). Shares warnedAbout() with warnOnce().
void warnOnceAbout(std::string_view key, std::string_view message);

// Has warnOnce() warned about `capability` in this process?
bool warnedAbout(std::string_view capability);

} // namespace mcrf
