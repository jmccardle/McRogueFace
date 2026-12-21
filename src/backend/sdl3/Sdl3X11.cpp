// Sdl3X11.cpp -- Sdl3X11.h: Xlib through SDL_LoadObject, Linux only (#732 S1).

#include "backend/sdl3/Sdl3X11.h"
#include "render/RenderDevice.h"   // DeviceError

#if defined(MCRF_SDL3_X11)

#include <SDL3/SDL.h>
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>

#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace mcrf::platform::sdl3::x11 {

namespace {

struct Xlib {
    SDL_SharedObject* so = nullptr;
    std::string error;   // why it is not usable, "" when it is
    ::Display* (*OpenDisplay)(const char*) = nullptr;
    int (*CloseDisplay)(::Display*) = nullptr;
    Atom (*InternAtom)(::Display*, const char*, Bool) = nullptr;
    int (*ChangeProperty)(::Display*, ::Window, Atom, Atom, int, int, const unsigned char*, int) = nullptr;
    int (*DeleteProperty)(::Display*, ::Window, Atom) = nullptr;
    int (*GetWindowProperty)(::Display*, ::Window, Atom, long, long, Bool, Atom, Atom*, int*,
                             unsigned long*, unsigned long*, unsigned char**) = nullptr;
    Status (*GetWindowAttributes)(::Display*, ::Window, XWindowAttributes*) = nullptr;
    ::Window (*GetSelectionOwner)(::Display*, Atom) = nullptr;
    Status (*MatchVisualInfo)(::Display*, int, int, int, XVisualInfo*) = nullptr;
    int (*Free)(void*) = nullptr;
    int (*Flush)(::Display*) = nullptr;
    int (*Sync)(::Display*, Bool) = nullptr;
    XErrorHandler (*SetErrorHandler)(XErrorHandler) = nullptr;
    int (*DefaultScreenOf)(::Display*) = nullptr;   // XDefaultScreen (DefaultScreen is a macro)
    ::Window (*RootWindowOf)(::Display*, int) = nullptr;   // XRootWindow
};

template <typename F>
bool load(Xlib& x, F& fn, const char* name)
{
    fn = reinterpret_cast<F>(SDL_LoadFunction(x.so, name));
    if (!fn && x.error.empty()) x.error = std::string("libX11.so.6 has no ") + name;
    return fn != nullptr;
}

Xlib& xlib()
{
    static Xlib x = [] {
        Xlib r;
        r.so = SDL_LoadObject("libX11.so.6");
        if (!r.so) {
            r.error = std::string("libX11.so.6 could not be loaded: ") + SDL_GetError();
            return r;
        }
        load(r, r.OpenDisplay, "XOpenDisplay");
        load(r, r.CloseDisplay, "XCloseDisplay");
        load(r, r.InternAtom, "XInternAtom");
        load(r, r.ChangeProperty, "XChangeProperty");
        load(r, r.DeleteProperty, "XDeleteProperty");
        load(r, r.GetWindowProperty, "XGetWindowProperty");
        load(r, r.GetWindowAttributes, "XGetWindowAttributes");
        load(r, r.GetSelectionOwner, "XGetSelectionOwner");
        load(r, r.MatchVisualInfo, "XMatchVisualInfo");
        load(r, r.Free, "XFree");
        load(r, r.Flush, "XFlush");
        load(r, r.Sync, "XSync");
        load(r, r.SetErrorHandler, "XSetErrorHandler");
        load(r, r.DefaultScreenOf, "XDefaultScreen");
        load(r, r.RootWindowOf, "XRootWindow");
        return r;
    }();
    return x;
}

// The connection a probe uses: the display SDL opens (DISPLAY), for the probe's scope only (a
// capability is read rarely; a connection kept open would outlive the X server it names).
// get() is null when it cannot be opened, with the reason in `why`.
class ProbeDisplay {
public:
    explicit ProbeDisplay(std::string* why)
    {
        Xlib& x = xlib();
        if (!x.error.empty()) {
            if (why) *why = x.error;
            return;
        }
        d_ = x.OpenDisplay(nullptr);
        if (!d_ && why) *why = "the X display could not be opened";
    }
    ~ProbeDisplay() { if (d_) xlib().CloseDisplay(d_); }
    ProbeDisplay(const ProbeDisplay&) = delete;
    ProbeDisplay& operator=(const ProbeDisplay&) = delete;
    ::Display* get() const { return d_; }
private:
    ::Display* d_ = nullptr;
};

// The X window and display behind an SDL window of the X11 driver.
bool native(SDL_Window* w, ::Display*& d, ::Window& xw)
{
    if (!w || !xlib().error.empty()) return false;
    const SDL_PropertiesID p = SDL_GetWindowProperties(w);
    d = static_cast<::Display*>(SDL_GetPointerProperty(p, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr));
    xw = static_cast<::Window>(SDL_GetNumberProperty(p, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0));
    return d && xw;
}

// A request that may name a window that no longer exists (a window manager's check window,
// left behind by one that died): the error is caught, not Xlib's default (which exits).
bool g_x_error = false;
int recordError(::Display*, XErrorEvent*)
{
    g_x_error = true;
    return 0;
}

// One 32-bit CARDINAL/WINDOW/ATOM property of `w` as a vector; empty when absent or on error.
std::vector<unsigned long> property32(::Display* d, ::Window w, const char* name, Atom type)
{
    Xlib& x = xlib();
    std::vector<unsigned long> out;
    Atom actual = None;
    int format = 0;
    unsigned long count = 0, after = 0;
    unsigned char* data = nullptr;
    g_x_error = false;
    XErrorHandler old = x.SetErrorHandler(recordError);
    const int status = x.GetWindowProperty(d, w, x.InternAtom(d, name, False), 0, 4096, False,
                                           type, &actual, &format, &count, &after, &data);
    x.Sync(d, False);
    x.SetErrorHandler(old);
    if (status == Success && !g_x_error && data && actual == type && format == 32) {
        // Xlib returns 32-bit items as longs.
        const long* items = reinterpret_cast<const long*>(data);
        out.assign(items, items + count);
    }
    if (data) x.Free(data);
    return out;
}

} // namespace

bool argbVisual()
{
    static const bool argb = [] {
        const char* v = std::getenv("MCRF_X11_VISUAL");
        if (!v || !*v || std::strcmp(v, "argb") == 0) return true;
        if (std::strcmp(v, "default") == 0) return false;
        throw mcrf::render::DeviceError(std::string("MCRF_X11_VISUAL='") + v + "': it must be 'argb' "
                                 "(every window on the 32-bit ARGB visual, the default) or "
                                 "'default' (SDL's own visual; no transparent windows)");
    }();
    return argb;
}

bool available(std::string* why)
{
    const Xlib& x = xlib();
    if (x.error.empty()) return true;
    if (why) *why = x.error;
    return false;
}

int depth(SDL_Window* w)
{
    ::Display* d;
    ::Window xw;
    if (!native(w, d, xw)) return 0;
    XWindowAttributes at{};
    if (!xlib().GetWindowAttributes(d, xw, &at)) return 0;
    return at.depth;
}

void setOpaque(SDL_Window* w, bool opaque)
{
    ::Display* d;
    ::Window xw;
    if (!native(w, d, xw)) return;
    Xlib& x = xlib();
    const Atom region_atom = x.InternAtom(d, "_NET_WM_OPAQUE_REGION", False);
    const Atom bypass_atom = x.InternAtom(d, "_NET_WM_BYPASS_COMPOSITOR", False);
    if (opaque) {
        int pw = 0, ph = 0;
        SDL_GetWindowSizeInPixels(w, &pw, &ph);
        const long region[4] = {0, 0, pw, ph};
        x.ChangeProperty(d, xw, region_atom, XA_CARDINAL, 32, PropModeReplace,
                         reinterpret_cast<const unsigned char*>(region), 4);
        // What SDL sets at creation for a normal window (SDL_x11window.c, X11_CreateWindow).
        if (SDL_GetHintBoolean(SDL_HINT_VIDEO_X11_NET_WM_BYPASS_COMPOSITOR, true)) {
            const long bypass = 1;
            x.ChangeProperty(d, xw, bypass_atom, XA_CARDINAL, 32, PropModeReplace,
                             reinterpret_cast<const unsigned char*>(&bypass), 1);
        } else {
            x.DeleteProperty(d, xw, bypass_atom);
        }
    } else {
        x.DeleteProperty(d, xw, region_atom);
        const long never = 2;   // EWMH: do not unredirect this window
        x.ChangeProperty(d, xw, bypass_atom, XA_CARDINAL, 32, PropModeReplace,
                         reinterpret_cast<const unsigned char*>(&never), 1);
    }
    x.Flush(d);
}

std::string compositor()
{
    std::string why;
    const ProbeDisplay probe(&why);
    ::Display* d = probe.get();
    if (!d) return why;
    Xlib& x = xlib();
    const std::string name = "_NET_WM_CM_S" + std::to_string(x.DefaultScreenOf(d));
    if (x.GetSelectionOwner(d, x.InternAtom(d, name.c_str(), False)) == None)
        return "no compositing manager is running (nothing owns " + name + ")";
    return "";
}

std::string wmSupports(const char* atom)
{
    std::string why;
    const ProbeDisplay probe(&why);
    ::Display* d = probe.get();
    if (!d) return why;
    Xlib& x = xlib();
    const ::Window root = x.RootWindowOf(d, x.DefaultScreenOf(d));
    // EWMH: a running window manager's check window names itself; a dead one's is gone.
    const auto check = property32(d, root, "_NET_SUPPORTING_WM_CHECK", XA_WINDOW);
    const bool running = !check.empty() &&
        [&] {
            const auto self = property32(d, ::Window(check[0]), "_NET_SUPPORTING_WM_CHECK", XA_WINDOW);
            return !self.empty() && self[0] == check[0];
        }();
    if (!running) return "no EWMH window manager is running";
    const Atom wanted = x.InternAtom(d, atom, False);
    for (unsigned long a : property32(d, root, "_NET_SUPPORTED", XA_ATOM))
        if (Atom(a) == wanted) return "";
    return std::string("the window manager does not support ") + atom;
}

std::string argbVisualAvailable()
{
    std::string why;
    const ProbeDisplay probe(&why);
    ::Display* d = probe.get();
    if (!d) return why;
    Xlib& x = xlib();
    XVisualInfo info{};
    if (!x.MatchVisualInfo(d, x.DefaultScreenOf(d), 32, TrueColor, &info))
        return "the X display has no 32-bit ARGB visual";
    return "";
}

} // namespace mcrf::platform::sdl3::x11

#endif // MCRF_SDL3_X11
