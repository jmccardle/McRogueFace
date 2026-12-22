#pragma once
// Capabilities.h -- what this build, on this host, can do (#732 S1, plan-732 Q11).
//
// The engine side of mcrfpy.capabilities (PyCapabilities.cpp) and `mcrogueface --capabilities`.
// One list of names, one reason per name. A capability is True when why() is "", else why() is
// one sentence that names it: "<name> is not available: <reason>". The RuntimeError an explicit
// request raises when the platform cannot honour it (Q4, src/Capability.h's rule) carries that
// same sentence. Values are live: a window manager or a compositor can start or stop.
//
// Headless (Q10): every window_* capability is False ("the run is headless"), and the window
// styles are only stored (mcrfpy.Window): nothing is asked of a window system, so nothing raises.
// Without an engine (the --capabilities flag), the window rows say what a windowed run gets.

#include <string>
#include <string_view>
#include <vector>

namespace mcrf::capabilities {

// The boolean capabilities, in report order.
const std::vector<const char*>& names();
bool known(std::string_view name);

// "" when `name` is available, else the sentence above. Throws std::out_of_range for a name
// that is not in names().
std::string why(std::string_view name);

// The descriptive values: "linux" | "windows" | "macos" | "web"; "sdl3" | "null"; the video
// driver ("" when none has started); the renderer ("" when there is no rasterizer).
std::string platform();
std::string backend();
std::string videoDriver();
std::string renderer();

// The text mcrfpy.capabilities.report() returns and --capabilities prints: one line per value
// and per capability, each False one with its reason.
std::string report();

} // namespace mcrf::capabilities
