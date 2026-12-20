// SDL2Types.h - the web shim: the subset of SFML 2.6's sf:: interface that the SFML backend
// uses, implemented over SDL2, OpenGL ES 2 and SDL2_mixer (#755, plan-755 option A).
//
// Only the SFML backend (src/backend/sfml/: SfmlDevice, SfmlPlatform, SfmlAudio, through
// Convert.h) and src/platform/ include this header; engine code never names sf:: (lint
// backend-leak). It holds exactly what that backend uses: the window and its events, the
// real-time keyboard/mouse queries, textures and render textures, one draw call (a vertex
// array with a transform, blend mode, texture and shader), fragment shaders with uniforms,
// and SDL_mixer-backed sounds and music. Drawn text, shapes, sprites and images are the
// engine's own (src/render/), so there is no sf::Text, sf::Font, sf::Shape, sf::Sprite or
// image loader here. Something the backend starts to use must be added here and to
// SDL2Renderer.cpp, as SFML 2.6 defines it.

#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <ostream>
#include <sstream>
#include <vector>
#include <unordered_map>
#include <algorithm>

// SDL2_mixer for audio (SoundBuffer/Sound/Music are header-only below)
#ifdef __EMSCRIPTEN__
#include <SDL_mixer.h>
#else
#include <SDL2/SDL_mixer.h>
#endif

namespace sf {

// =============================================================================
// Type Aliases (SFML compatibility)
// =============================================================================

using Uint8 = uint8_t;
using Uint16 = uint16_t;
using Uint32 = uint32_t;
using Uint64 = uint64_t;
using Int16 = int16_t;

// =============================================================================
// Vector, Color, Rect
// =============================================================================

template<typename T>
struct Vector2 {
    T x = 0;
    T y = 0;

    Vector2() = default;
    Vector2(T x_, T y_) : x(x_), y(y_) {}
};

using Vector2f = Vector2<float>;
using Vector2i = Vector2<int>;
using Vector2u = Vector2<unsigned int>;

struct Color {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    uint8_t a = 255;

    Color() = default;
    Color(uint8_t r_, uint8_t g_, uint8_t b_, uint8_t a_ = 255) : r(r_), g(g_), b(b_), a(a_) {}
};

template<typename T>
struct Rect {
    T left = 0;
    T top = 0;
    T width = 0;
    T height = 0;

    Rect() = default;
    Rect(T left_, T top_, T width_, T height_) : left(left_), top(top_), width(width_), height(height_) {}
};

using FloatRect = Rect<float>;
using IntRect = Rect<int>;

// =============================================================================
// Time (audio durations and offsets)
// =============================================================================

class Time {
    int64_t microseconds_ = 0;
public:
    Time() = default;
    float asSeconds() const { return microseconds_ / 1000000.0f; }

    friend Time seconds(float amount);
};

inline Time seconds(float amount) { Time t; t.microseconds_ = static_cast<int64_t>(amount * 1000000); return t; }

// =============================================================================
// Transform (a draw's 2D affine transform)
// =============================================================================

class Transform {
    // 3x3 matrix stored column-major:
    // [ a c tx ]     [ m[0] m[3] m[6] ]
    // [ b d ty ] ->  [ m[1] m[4] m[7] ]
    // [ 0 0 1  ]     [ m[2] m[5] m[8] ]
    float m[9] = {1,0,0, 0,1,0, 0,0,1};

public:
    Transform() = default;
    // As sf::Transform's: the 3x3 matrix given row by row.
    Transform(float a00, float a01, float a02,
              float a10, float a11, float a12,
              float a20, float a21, float a22)
        : m{a00, a10, a20, a01, a11, a21, a02, a12, a22} {}

    Vector2f transformPoint(const Vector2f& point) const {
        return Vector2f(m[0] * point.x + m[3] * point.y + m[6],
                        m[1] * point.x + m[4] * point.y + m[7]);
    }
};

// =============================================================================
// Vertex
// =============================================================================

// Laid out as sf::Vertex (render::Vertex is passed as one, SfmlDevice.cpp asserts it).
struct Vertex {
    Vector2f position;
    Color color;
    Vector2f texCoords;
};

// =============================================================================
// View (a world rectangle and the viewport it is drawn into)
// =============================================================================

class View {
    Vector2f center_;
    Vector2f size_;
    FloatRect viewport_{0, 0, 1, 1};
public:
    View() : center_(0, 0), size_(1000, 1000) {}
    View(const FloatRect& rect) : center_(rect.left + rect.width/2, rect.top + rect.height/2), size_(rect.width, rect.height) {}

    void setViewport(const FloatRect& viewport) { viewport_ = viewport; }

    const Vector2f& getCenter() const { return center_; }
    const Vector2f& getSize() const { return size_; }
    const FloatRect& getViewport() const { return viewport_; }
};

// =============================================================================
// Rendering Types
// =============================================================================

enum PrimitiveType {
    Triangles,
    TriangleStrip
};

// BlendMode: the SFML 2.x interface (factors + equations, separate colour/alpha).
// #562: the SDL2 renderer applies these with glBlendFuncSeparate/glBlendEquationSeparate.
struct BlendMode {
    enum Factor {
        Zero, One, SrcColor, OneMinusSrcColor, DstColor, OneMinusDstColor,
        SrcAlpha, OneMinusSrcAlpha, DstAlpha, OneMinusDstAlpha
    };
    enum Equation { Add, Subtract, ReverseSubtract };

    // Default is SFML's BlendAlpha.
    BlendMode()
        : colorSrcFactor(SrcAlpha), colorDstFactor(OneMinusSrcAlpha), colorEquation(Add),
          alphaSrcFactor(One), alphaDstFactor(OneMinusSrcAlpha), alphaEquation(Add) {}
    BlendMode(Factor src, Factor dst, Equation eq = Add)
        : colorSrcFactor(src), colorDstFactor(dst), colorEquation(eq),
          alphaSrcFactor(src), alphaDstFactor(dst), alphaEquation(eq) {}
    BlendMode(Factor colorSrc, Factor colorDst, Equation colorEq,
              Factor alphaSrc, Factor alphaDst, Equation alphaEq)
        : colorSrcFactor(colorSrc), colorDstFactor(colorDst), colorEquation(colorEq),
          alphaSrcFactor(alphaSrc), alphaDstFactor(alphaDst), alphaEquation(alphaEq) {}

    Factor colorSrcFactor, colorDstFactor;
    Equation colorEquation;
    Factor alphaSrcFactor, alphaDstFactor;
    Equation alphaEquation;
};
inline const BlendMode BlendAlpha(BlendMode::SrcAlpha, BlendMode::OneMinusSrcAlpha, BlendMode::Add,
                                  BlendMode::One, BlendMode::OneMinusSrcAlpha, BlendMode::Add);
inline const BlendMode BlendAdd(BlendMode::SrcAlpha, BlendMode::One, BlendMode::Add,
                                BlendMode::One, BlendMode::One, BlendMode::Add);

class Shader;
class Texture;

struct RenderStates {
    Transform transform;
    BlendMode blendMode;
    const Texture* texture = nullptr;   // #539: for textured vertex arrays, as in SFML
    const Shader* shader = nullptr;
};

// =============================================================================
// Image (what Texture::copyToImage returns)
// =============================================================================

class Image {
    Vector2u size_;
    std::vector<Uint8> pixels_;
public:
    Image() = default;

    // Every pixel `color`.
    void create(unsigned int width, unsigned int height, const Color& color) {
        size_ = Vector2u(width, height);
        pixels_.resize(static_cast<size_t>(width) * height * 4);
        for (size_t i = 0; i < pixels_.size(); i += 4) {
            pixels_[i] = color.r; pixels_[i + 1] = color.g;
            pixels_[i + 2] = color.b; pixels_[i + 3] = color.a;
        }
    }

    void create(unsigned int width, unsigned int height, const Uint8* pixels) {
        size_ = Vector2u(width, height);
        size_t byteCount = static_cast<size_t>(width) * height * 4;
        pixels_.assign(pixels, pixels + byteCount);
    }

    Vector2u getSize() const { return size_; }
    const Uint8* getPixelsPtr() const { return pixels_.data(); }
};

// =============================================================================
// Texture
// =============================================================================

class RenderWindow;

class Texture {
    Vector2u size_;
    unsigned int textureId_ = 0;  // OpenGL texture handle (0 = not created)
    bool flippedY_ = false;       // True for RenderTexture (FBO) textures

public:
    Texture() = default;
    ~Texture();  // Implemented in SDL2Renderer.cpp (deletes GL texture)

    // One GL texture, one owner.
    Texture(const Texture&) = delete;
    Texture& operator=(const Texture&) = delete;

    bool create(unsigned int width, unsigned int height);  // Implemented in SDL2Renderer.cpp
    static unsigned int getMaximumSize();  // GL_MAX_TEXTURE_SIZE; implemented in SDL2Renderer.cpp

    Vector2u getSize() const { return size_; }
    void setSize(unsigned int width, unsigned int height) { size_ = Vector2u(width, height); }
    void setFlippedY(bool flipped) { flippedY_ = flipped; }
    bool isFlippedY() const { return flippedY_; }
    void setSmooth(bool smooth);  // Implemented in SDL2Renderer.cpp

    Image copyToImage() const;  // Implemented in SDL2Renderer.cpp
    void update(const Uint8* pixels, unsigned int width, unsigned int height, unsigned int x, unsigned int y);

    unsigned int getNativeHandle() const { return textureId_; }
    void setNativeHandle(unsigned int id) { textureId_ = id; }
};

// =============================================================================
// RenderTarget (base class for rendering)
// =============================================================================

class RenderTarget {
protected:
    Vector2u size_;
public:
    virtual ~RenderTarget() = default;

    virtual Vector2u getSize() const { return size_; }
    virtual void clear(const Color& color);  // Implemented in SDL2Renderer.cpp

    void draw(const Vertex* vertices, size_t vertexCount, PrimitiveType type, const RenderStates& states);

    void setView(const View& view);  // Implemented in SDL2Renderer.cpp - applies glViewport + projection
};

// =============================================================================
// RenderTexture (Framebuffer Object)
// =============================================================================

class RenderTexture : public RenderTarget {
    Texture texture_;
    unsigned int fboId_ = 0;  // OpenGL FBO handle
public:
    RenderTexture() = default;
    ~RenderTexture();  // Implemented in SDL2Renderer.cpp

    bool create(unsigned int width, unsigned int height);  // Implemented in SDL2Renderer.cpp

    void clear(const Color& color) override;  // Implemented in SDL2Renderer.cpp
    void display();  // Implemented in SDL2Renderer.cpp
    // #755 S5: what clear() does to start drawing into this texture (bind its framebuffer,
    // push a render state sized to it), without clearing it: a pass that keeps the contents.
    // display() ends it, as it ends a cleared one.
    void bindForDrawing();  // Implemented in SDL2Renderer.cpp

    const Texture& getTexture() const { return texture_; }
    void setSmooth(bool smooth) { texture_.setSmooth(smooth); }
};

// =============================================================================
// RenderWindow
// =============================================================================

namespace Style {
    enum {
        Titlebar = 1 << 0,
        Resize = 1 << 1,
        Close = 1 << 2,
        Fullscreen = 1 << 3
    };
}

class VideoMode {
public:
    unsigned int width = 0;
    unsigned int height = 0;
    unsigned int bitsPerPixel = 32;

    VideoMode() = default;
    VideoMode(unsigned int w, unsigned int h, unsigned int bpp = 32) : width(w), height(h), bitsPerPixel(bpp) {}

    static VideoMode getDesktopMode();  // Implemented in SDL2Renderer.cpp
};

struct Event;

class RenderWindow : public RenderTarget {
    bool open_ = false;

    // SDL2 handles (void* to avoid SDL header dependency)
    void* sdlWindow_ = nullptr;
    void* glContext_ = nullptr;

public:
    RenderWindow() = default;
    ~RenderWindow();  // Implemented in SDL2Renderer.cpp

    void create(VideoMode mode, const std::string& title, uint32_t style);  // Implemented in SDL2Renderer.cpp

    void close();  // Implemented in SDL2Renderer.cpp
    bool isOpen() const { return open_; }

    void clear(const Color& color) override;  // Implemented in SDL2Renderer.cpp
    void display();  // Implemented in SDL2Renderer.cpp

    void setTitle(const std::string& title);  // Implemented in SDL2Renderer.cpp
    bool hasFocus() const;                    // #591: SDL_WINDOW_INPUT_FOCUS; SDL2Renderer.cpp
    void setFramerateLimit(unsigned int limit);  // Implemented in SDL2Renderer.cpp
    void setVerticalSyncEnabled(bool enabled);  // Implemented in SDL2Renderer.cpp
    void setVisible(bool visible);  // Implemented in SDL2Renderer.cpp
    void setMouseCursorVisible(bool visible);  // Implemented in SDL2Renderer.cpp
    void setMouseCursorGrabbed(bool grabbed);  // Implemented in SDL2Renderer.cpp

    void setPosition(const Vector2i& position);  // Implemented in SDL2Renderer.cpp
    Vector2u getSize() const override { return size_; }
    void setSize(const Vector2u& size);  // Implemented in SDL2Renderer.cpp

    bool pollEvent(Event& event);  // Implemented in SDL2Renderer.cpp
};

// =============================================================================
// Audio (SDL2_mixer backed)
// =============================================================================

class SoundBuffer {
    Mix_Chunk* chunk_ = nullptr;
    Time duration_;

public:
    SoundBuffer() = default;
    ~SoundBuffer() {
        if (chunk_) {
            Mix_FreeChunk(chunk_);
            chunk_ = nullptr;
        }
    }

    // No copy (Mix_Chunk ownership)
    SoundBuffer(const SoundBuffer&) = delete;
    SoundBuffer& operator=(const SoundBuffer&) = delete;

    bool loadFromFile(const std::string& filename) {
        if (chunk_) { Mix_FreeChunk(chunk_); chunk_ = nullptr; }
        chunk_ = Mix_LoadWAV(filename.c_str());
        if (!chunk_) return false;
        computeDuration();
        return true;
    }

    bool loadFromSamples(const Int16* samples, Uint64 sampleCount, unsigned int channelCount, unsigned int sampleRate) {
        if (chunk_) { Mix_FreeChunk(chunk_); chunk_ = nullptr; }
        // Build a WAV file in memory: 44-byte header + PCM data
        uint32_t dataSize = static_cast<uint32_t>(sampleCount * sizeof(Int16));
        uint32_t fileSize = 44 + dataSize;
        std::vector<uint8_t> wav(fileSize);
        uint8_t* p = wav.data();
        // RIFF header
        memcpy(p, "RIFF", 4); p += 4;
        uint32_t chunkSize = fileSize - 8;
        memcpy(p, &chunkSize, 4); p += 4;
        memcpy(p, "WAVE", 4); p += 4;
        // fmt sub-chunk
        memcpy(p, "fmt ", 4); p += 4;
        uint32_t fmtSize = 16;
        memcpy(p, &fmtSize, 4); p += 4;
        uint16_t audioFormat = 1; // PCM
        memcpy(p, &audioFormat, 2); p += 2;
        uint16_t numChannels = static_cast<uint16_t>(channelCount);
        memcpy(p, &numChannels, 2); p += 2;
        uint32_t sr = sampleRate;
        memcpy(p, &sr, 4); p += 4;
        uint32_t byteRate = sampleRate * channelCount * 2;
        memcpy(p, &byteRate, 4); p += 4;
        uint16_t blockAlign = static_cast<uint16_t>(channelCount * 2);
        memcpy(p, &blockAlign, 2); p += 2;
        uint16_t bitsPerSample = 16;
        memcpy(p, &bitsPerSample, 2); p += 2;
        // data sub-chunk
        memcpy(p, "data", 4); p += 4;
        memcpy(p, &dataSize, 4); p += 4;
        memcpy(p, samples, dataSize);
        // Load via SDL_mixer
        SDL_RWops* rw = SDL_RWFromConstMem(wav.data(), static_cast<int>(fileSize));
        if (!rw) return false;
        chunk_ = Mix_LoadWAV_RW(rw, 1);
        if (!chunk_) return false;
        computeDuration();
        return true;
    }

    Time getDuration() const { return duration_; }
    Mix_Chunk* getChunk() const { return chunk_; }
    unsigned int getSampleRate() const { return 44100; } // SDL_mixer default
    unsigned int getChannelCount() const { return 1; }   // Approximate

private:
    void computeDuration() {
        if (!chunk_) { duration_ = Time(); return; }
        int freq = 0, channels = 0;
        Uint16 format = 0;
        Mix_QuerySpec(&freq, &format, &channels);
        if (freq == 0 || channels == 0) { duration_ = Time(); return; }
        // Compute bytes per sample based on format
        int bytesPerSample = 2;  // Default 16-bit
        if (format == AUDIO_U8 || format == AUDIO_S8) bytesPerSample = 1;
        else if (format == AUDIO_S32LSB || format == AUDIO_S32MSB) bytesPerSample = 4;
        else if (format == AUDIO_F32LSB || format == AUDIO_F32MSB) bytesPerSample = 4;
        int totalSamples = chunk_->alen / (bytesPerSample * channels);
        float secs = static_cast<float>(totalSamples) / static_cast<float>(freq);
        duration_ = seconds(secs);
    }
};

class Sound;

// Channel tracking: maps SDL_mixer channel indices to Sound* owners
// Defined as inline to keep header-only and avoid multiple definition issues
inline Sound* g_channelOwners[16] = {};

class Sound {
public:
    enum Status { Stopped, Paused, Playing };

    explicit Sound(const SoundBuffer& buffer) : chunk_(buffer.getChunk()) {}

    ~Sound() {
        // Release our channel claim
        if (channel_ >= 0 && channel_ < 16) {
            if (g_channelOwners[channel_] == this) {
                Mix_HaltChannel(channel_);
                g_channelOwners[channel_] = nullptr;
            }
            channel_ = -1;
        }
    }

    // No copy (channel ownership)
    Sound(const Sound&) = delete;
    Sound& operator=(const Sound&) = delete;

    void play() {
        if (!chunk_) return;
        channel_ = Mix_PlayChannel(-1, chunk_, loop_ ? -1 : 0);
        if (channel_ >= 0 && channel_ < 16) {
            // Clear any previous owner on this channel
            if (g_channelOwners[channel_] && g_channelOwners[channel_] != this) {
                g_channelOwners[channel_]->channel_ = -1;
            }
            g_channelOwners[channel_] = this;
            Mix_Volume(channel_, static_cast<int>(volume_ * 128.f / 100.f));
        }
    }

    void pause() {
        if (channel_ >= 0) Mix_Pause(channel_);
    }

    void stop() {
        if (channel_ >= 0) {
            Mix_HaltChannel(channel_);
            if (channel_ < 16 && g_channelOwners[channel_] == this) {
                g_channelOwners[channel_] = nullptr;
            }
            channel_ = -1;
        }
    }

    Status getStatus() const {
        if (channel_ < 0) return Stopped;
        if (Mix_Paused(channel_)) return Paused;
        if (Mix_Playing(channel_)) return Playing;
        return Stopped;
    }

    void setVolume(float vol) {
        volume_ = std::clamp(vol, 0.f, 100.f);
        if (channel_ >= 0) {
            Mix_Volume(channel_, static_cast<int>(volume_ * 128.f / 100.f));
        }
    }

    void setLoop(bool loop) { loop_ = loop; }

    // Pitch: SDL_mixer doesn't support per-channel pitch, so store value only
    void setPitch(float pitch) { pitch_ = pitch; }

    // Called by Mix_ChannelFinished callback
    static void onChannelFinished(int channel) {
        if (channel >= 0 && channel < 16 && g_channelOwners[channel]) {
            g_channelOwners[channel]->channel_ = -1;
            g_channelOwners[channel] = nullptr;
        }
    }

private:
    Mix_Chunk* chunk_ = nullptr;  // Borrowed from SoundBuffer
    int channel_ = -1;
    float volume_ = 100.f;
    float pitch_ = 1.0f;
    bool loop_ = false;
};

class Music {
public:
    enum Status { Stopped, Paused, Playing };

    Music() = default;
    ~Music() {
        if (music_) {
            Mix_FreeMusic(music_);
            music_ = nullptr;
        }
    }

    // No copy (global music channel)
    Music(const Music&) = delete;
    Music& operator=(const Music&) = delete;

    bool openFromFile(const std::string& filename) {
        if (music_) { Mix_FreeMusic(music_); music_ = nullptr; }
        music_ = Mix_LoadMUS(filename.c_str());
        return music_ != nullptr;
    }

    void play() {
        if (!music_) return;
        Mix_PlayMusic(music_, loop_ ? -1 : 0);
        Mix_VolumeMusic(static_cast<int>(volume_ * 128.f / 100.f));
    }

    void pause() {
        Mix_PauseMusic();
    }

    void stop() {
        Mix_HaltMusic();
    }

    Status getStatus() const {
        if (Mix_PausedMusic()) return Paused;
        if (Mix_PlayingMusic()) return Playing;
        return Stopped;
    }

    void setVolume(float vol) {
        volume_ = std::clamp(vol, 0.f, 100.f);
        Mix_VolumeMusic(static_cast<int>(volume_ * 128.f / 100.f));
    }

    void setLoop(bool loop) { loop_ = loop; }

    // Duration not available in Emscripten's SDL_mixer 2.0.2
    Time getDuration() const { return Time(); }

    // Playing offset getter not available in Emscripten's SDL_mixer 2.0.2
    Time getPlayingOffset() const { return Time(); }

    // Setter works for OGG via Mix_SetMusicPosition
    void setPlayingOffset(Time offset) {
        if (music_) Mix_SetMusicPosition(static_cast<double>(offset.asSeconds()));
    }

private:
    Mix_Music* music_ = nullptr;
    float volume_ = 100.f;
    bool loop_ = false;
};

// =============================================================================
// Input (Keyboard and Mouse)
// =============================================================================

class Keyboard {
public:
    // SFML 2.6's values (Convert.h asserts each against mcrf::Key).
    enum Key {
        Unknown = -1,
        A = 0, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
        Num0, Num1, Num2, Num3, Num4, Num5, Num6, Num7, Num8, Num9,
        Escape, LControl, LShift, LAlt, LSystem, RControl, RShift, RAlt, RSystem,
        Menu, LBracket, RBracket, Semicolon, Comma, Period, Apostrophe, Slash, Backslash,
        Grave, Equal, Hyphen, Space, Enter, Backspace, Tab, PageUp, PageDown, End, Home,
        Insert, Delete, Add, Subtract, Multiply, Divide,
        Left, Right, Up, Down,
        Numpad0, Numpad1, Numpad2, Numpad3, Numpad4, Numpad5, Numpad6, Numpad7, Numpad8, Numpad9,
        F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12, F13, F14, F15,
        Pause,
        KeyCount
    };

    static bool isKeyPressed(Key key);  // Implemented in SDL2Renderer.cpp
};

class Mouse {
public:
    enum Button { Left, Right, Middle, XButton1, XButton2, ButtonCount };
    enum Wheel { VerticalWheel, HorizontalWheel };

    static bool isButtonPressed(Button button);  // Implemented in SDL2Renderer.cpp
};

// =============================================================================
// Event System
// =============================================================================

struct Event {
    enum EventType {
        Closed,
        Resized,
        LostFocus,
        GainedFocus,
        TextEntered,
        KeyPressed,
        KeyReleased,
        MouseWheelScrolled,
        MouseButtonPressed,
        MouseButtonReleased,
        MouseMoved,
        MouseEntered,
        MouseLeft
    };

    struct SizeEvent { unsigned int width, height; };
    struct KeyEvent { Keyboard::Key code; bool alt, control, shift, system; };
    struct TextEvent { uint32_t unicode; };
    struct MouseMoveEvent { int x, y; };
    struct MouseButtonEvent { Mouse::Button button; int x, y; };
    struct MouseWheelScrollEvent { Mouse::Wheel wheel; float delta; int x, y; };

    EventType type;
    union {
        SizeEvent size;
        KeyEvent key;
        TextEvent text;
        MouseMoveEvent mouseMove;
        MouseButtonEvent mouseButton;
        MouseWheelScrollEvent mouseWheelScroll;
    };
};

// =============================================================================
// GLSL Types (for shader uniforms)
// =============================================================================

namespace Glsl {
    using Vec2 = Vector2f;

    struct Vec3 {
        float x = 0, y = 0, z = 0;
        Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}
    };

    struct Vec4 {
        float x = 0, y = 0, z = 0, w = 0;
        Vec4(float x_, float y_, float z_, float w_) : x(x_), y(y_), z(z_), w(w_) {}
    };
} // namespace Glsl

struct CurrentTextureType {};

// =============================================================================
// Shader (a fragment shader over the built-in vertex stage)
// =============================================================================

class Shader {
    unsigned int programId_ = 0;  // OpenGL shader program handle
    bool loaded_ = false;
    // Uniform locations by name, looked up once per program (as sf::Shader caches them; -1 for
    // a name the program does not have). #755 S6: every draw with a shader sets its snapshot.
    std::unordered_map<std::string, int> locations_;
    int location(const std::string& name);   // Implemented in SDL2Renderer.cpp

public:
    enum Type { Vertex, Geometry, Fragment };
    static const CurrentTextureType CurrentTexture;

    Shader() = default;
    ~Shader();  // Implemented in SDL2Renderer.cpp
    Shader(const Shader&) = delete;
    Shader& operator=(const Shader&) = delete;

    bool loadFromMemory(const std::string& shader, Type type);  // Implemented in SDL2Renderer.cpp

    void setUniform(const std::string& name, float x);  // Implemented in SDL2Renderer.cpp
    void setUniform(const std::string& name, const Glsl::Vec2& v);
    void setUniform(const std::string& name, const Glsl::Vec3& v);
    void setUniform(const std::string& name, const Glsl::Vec4& v);
    void setUniform(const std::string& name, CurrentTextureType);

    static bool isAvailable();  // Implemented in SDL2Renderer.cpp

    unsigned int getNativeHandle() const { return programId_; }
    bool isLoaded() const { return loaded_; }
};

inline const CurrentTextureType Shader::CurrentTexture{};

// =============================================================================
// Error stream (SfmlDevice redirects it to read a shader's info log)
// =============================================================================

inline std::ostream& err() {
    static std::stringstream stream;
    return stream;
}

} // namespace sf
