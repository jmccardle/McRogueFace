#pragma once
// #754, #755 S11: the engine's own value, math and input-enum types.
//
// Engine code says mcrf::Vector2f, mcrf::Color, mcrf::Key, ... These are engine structs: no
// backend header is included here or by Common.h, and only the backend (src/backend/<name>/)
// converts to its library's types. `make lint-bindings` fails on an SDL header outside
// src/backend/sdl3/, and on any sf:: name or SFML header anywhere (rule backend-leak).
//
// Each type has the API the engine uses and no more; where it computes something (Rect::
// contains) it computes exactly what SFML 2.6 computed (the types were SFML's until #754), so
// frames stayed byte-identical. Layouts are fixed (Vector2<T>: x, y; Color: r, g, b, a bytes).
//
// The input enums keep SFML 2.6's numeric values (Key::Unknown = -1, Key::A = 0, ...):
// mcrfpy.Key, mcrfpy.MouseButton and api/manifest.json expose them, so they never change.
// The static_asserts below pin them; the SDL3 backend's key table (backend/sdl3/Sdl3Keys.h)
// lists every Key once, and tests/integration/platform_key_table_x11_test.py checks each
// value against a real keyboard.
//
// Included by Common.h; include Common.h, not this file.
// Fixed-width integers are std:: (<cstdint>), not sf::Uint8 and friends.

#include <cstdint>

namespace mcrf {

template <typename T>
struct Vector2 {
    T x = 0;
    T y = 0;

    constexpr Vector2() = default;
    constexpr Vector2(T x_, T y_) : x(x_), y(y_) {}
    template <typename U>
    constexpr explicit Vector2(const Vector2<U>& o) : x(static_cast<T>(o.x)), y(static_cast<T>(o.y)) {}

    constexpr Vector2 operator-() const { return Vector2(-x, -y); }
    constexpr Vector2 operator+(const Vector2& r) const { return Vector2(x + r.x, y + r.y); }
    constexpr Vector2 operator-(const Vector2& r) const { return Vector2(x - r.x, y - r.y); }
    constexpr Vector2 operator*(T s) const { return Vector2(x * s, y * s); }
    constexpr Vector2 operator/(T s) const { return Vector2(x / s, y / s); }
    Vector2& operator+=(const Vector2& r) { x += r.x; y += r.y; return *this; }
    Vector2& operator-=(const Vector2& r) { x -= r.x; y -= r.y; return *this; }
    Vector2& operator*=(T s) { x *= s; y *= s; return *this; }
    Vector2& operator/=(T s) { x /= s; y /= s; return *this; }
    constexpr bool operator==(const Vector2& r) const { return x == r.x && y == r.y; }
    constexpr bool operator!=(const Vector2& r) const { return !(*this == r); }
};

template <typename T>
constexpr Vector2<T> operator*(T s, const Vector2<T>& v) { return v * s; }

using Vector2f = Vector2<float>;
using Vector2i = Vector2<int>;
using Vector2u = Vector2<unsigned int>;

template <typename T>
struct Rect {
    T left = 0;
    T top = 0;
    T width = 0;
    T height = 0;

    constexpr Rect() = default;
    constexpr Rect(T l, T t, T w, T h) : left(l), top(t), width(w), height(h) {}
    constexpr Rect(const Vector2<T>& position, const Vector2<T>& size)
        : left(position.x), top(position.y), width(size.x), height(size.y) {}

    // As sf::Rect::contains: half-open, and a negative width or height spans to the left/up.
    constexpr bool contains(T x, T y) const {
        const T x2 = static_cast<T>(left + width), y2 = static_cast<T>(top + height);
        const T min_x = left < x2 ? left : x2, max_x = left < x2 ? x2 : left;
        const T min_y = top < y2 ? top : y2, max_y = top < y2 ? y2 : top;
        return x >= min_x && x < max_x && y >= min_y && y < max_y;
    }
    constexpr bool contains(const Vector2<T>& p) const { return contains(p.x, p.y); }
};

using FloatRect = Rect<float>;
using IntRect = Rect<int>;

struct Color {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    std::uint8_t a = 255;

    constexpr Color() = default;
    constexpr Color(std::uint8_t r_, std::uint8_t g_, std::uint8_t b_, std::uint8_t a_ = 255)
        : r(r_), g(g_), b(b_), a(a_) {}

    constexpr bool operator==(const Color& o) const { return r == o.r && g == o.g && b == o.b && a == o.a; }
    constexpr bool operator!=(const Color& o) const { return !(*this == o); }

    static const Color Black;
    static const Color White;
    static const Color Red;
    static const Color Green;
    static const Color Blue;
    static const Color Yellow;
    static const Color Magenta;
    static const Color Cyan;
    static const Color Transparent;
};

inline constexpr Color Color::Black{0, 0, 0};
inline constexpr Color Color::White{255, 255, 255};
inline constexpr Color Color::Red{255, 0, 0};
inline constexpr Color Color::Green{0, 255, 0};
inline constexpr Color Color::Blue{0, 0, 255};
inline constexpr Color Color::Yellow{255, 255, 0};
inline constexpr Color Color::Magenta{255, 0, 255};
inline constexpr Color Color::Cyan{0, 255, 255};
inline constexpr Color Color::Transparent{0, 0, 0, 0};

// Keyboard keys, in SFML 2.6's order: Unknown is -1, then A = 0 onward, KeyCount last.
#define MCRF_KEY_LIST(key_) \
    key_(A) key_(B) key_(C) key_(D) key_(E) key_(F) key_(G) key_(H) key_(I) key_(J) key_(K) \
    key_(L) key_(M) key_(N) key_(O) key_(P) key_(Q) key_(R) key_(S) key_(T) key_(U) key_(V) \
    key_(W) key_(X) key_(Y) key_(Z) key_(Num0) key_(Num1) key_(Num2) key_(Num3) key_(Num4) \
    key_(Num5) key_(Num6) key_(Num7) key_(Num8) key_(Num9) key_(Escape) key_(LControl) \
    key_(LShift) key_(LAlt) key_(LSystem) key_(RControl) key_(RShift) key_(RAlt) key_(RSystem) \
    key_(Menu) key_(LBracket) key_(RBracket) key_(Semicolon) key_(Comma) key_(Period) \
    key_(Apostrophe) key_(Slash) key_(Backslash) key_(Grave) key_(Equal) key_(Hyphen) \
    key_(Space) key_(Enter) key_(Backspace) key_(Tab) key_(PageUp) key_(PageDown) key_(End) \
    key_(Home) key_(Insert) key_(Delete) key_(Add) key_(Subtract) key_(Multiply) key_(Divide) \
    key_(Left) key_(Right) key_(Up) key_(Down) key_(Numpad0) key_(Numpad1) key_(Numpad2) \
    key_(Numpad3) key_(Numpad4) key_(Numpad5) key_(Numpad6) key_(Numpad7) key_(Numpad8) \
    key_(Numpad9) key_(F1) key_(F2) key_(F3) key_(F4) key_(F5) key_(F6) key_(F7) key_(F8) \
    key_(F9) key_(F10) key_(F11) key_(F12) key_(F13) key_(F14) key_(F15) key_(Pause)

// The enums are unscoped inside a struct, as SFML's were (mcrf::Key::A; an int converts
// implicitly), and the structs keep Key::Left apart from MouseButton::Left.
struct KeyboardEnum {
    enum Key : int {
        Unknown = -1,
#define MCRF_KEY_ENUMERATOR(name) name,
        MCRF_KEY_LIST(MCRF_KEY_ENUMERATOR)
#undef MCRF_KEY_ENUMERATOR
        KeyCount
    };
};
static_assert(KeyboardEnum::A == 0 && KeyboardEnum::Pause == 100 && KeyboardEnum::KeyCount == 101,
              "mcrf::Key keeps SFML 2.6's values");

struct MouseEnum {
    enum Button : int { Left, Right, Middle, XButton1, XButton2, ButtonCount };
    enum Wheel : int { VerticalWheel, HorizontalWheel };
};
static_assert(MouseEnum::Left == 0 && MouseEnum::Right == 1 && MouseEnum::Middle == 2 &&
              MouseEnum::XButton1 == 3 && MouseEnum::XButton2 == 4 && MouseEnum::ButtonCount == 5,
              "mcrf::MouseButton keeps SFML 2.6's values (mcrfpy.MouseButton's)");
static_assert(MouseEnum::VerticalWheel == 0 && MouseEnum::HorizontalWheel == 1,
              "mcrf::MouseWheel keeps SFML 2.6's values");

using Key         = KeyboardEnum::Key;
using MouseButton = MouseEnum::Button;
using MouseWheel  = MouseEnum::Wheel;

} // namespace mcrf
