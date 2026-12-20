#pragma once
// #755 S12: the build lacks a capability (plan-755 §2.10, the fallback principle).
//
//   * A capability absent from a build degrades where the work can still be done another way
//     (or is a no-op by nature, such as sound with no audio device), warns once, and is
//     queryable: the render device's Caps (render/RenderTypes.h) says what it has.
//   * An explicit request that cannot be met, or an operation that failed, raises.
//
// warnOnce() is the one warning: the first call for a capability prints it to stderr, later
// calls for the same capability print nothing. C++ only (#755 Q10: no mcrfpy.capabilities
// until a backend that actually lacks something designs its Python shape).

#include <string_view>

namespace mcrf {

// "[McRogueFace] Warning: this build has no <capability>: <what>", once per capability.
// Callable from any thread.
void warnOnce(std::string_view capability, std::string_view what);

// Has warnOnce() warned about `capability` in this process?
bool warnedAbout(std::string_view capability);

} // namespace mcrf
