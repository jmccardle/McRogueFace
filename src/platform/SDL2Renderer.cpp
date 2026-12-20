// SDL2Renderer.cpp - the web shim's implementation (#755 option A): the sf:: types declared
// in SDL2Types.h, over SDL2 and OpenGL ES 2

#ifdef MCRF_SDL2

#include "SDL2Renderer.h"
#include "SDL2Types.h"
#include "../Utf8.h"  // #477: SDL_TEXTINPUT is UTF-8

#include <iostream>
#include <cstring>
#include <cstdlib>
#include <deque>
#include <vector>

// SDL2 and OpenGL ES 2 headers
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include <emscripten/html5.h>
// Emscripten's USE_SDL=2 port puts headers directly in include path
#include <SDL.h>
#include <SDL_mixer.h>
#include <GLES2/gl2.h>
#else
#include <SDL2/SDL.h>
#include <SDL2/SDL_mixer.h>
#include <SDL2/SDL_opengl.h>
// Desktop OpenGL - we'll use GL 2.1 compatible subset that matches GLES2
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#endif

namespace sf {

// #495: code points of a multi-character SDL_TEXTINPUT still to be delivered as TextEntered.
static std::deque<uint32_t> g_pendingText;

// #548: SDL reports one SDL_MOUSEWHEEL with both axes for a diagonal scroll; sf::Event holds
// one axis. The vertical event is returned at once, the horizontal one waits here.
struct PendingWheel { bool valid = false; float delta = 0; int x = 0, y = 0; };
static PendingWheel g_pendingWheel;

// SDL_Event -> sf::Event (false: ignore it), and the scancode / button tables; defined below.
static bool translateSDLEvent(const SDL_Event& sdlEvent, Event& sfEvent);
static int sdlScancodeToSfKey(int sdlScancode);
static int sfKeyToSdlScancode(int sfKey);
static int sdlButtonToSfButton(int sdlButton);
static int sfButtonToSdlButton(int sfButton);

// =============================================================================
// Built-in Shaders (GLSL ES 2.0 / GLSL 1.20 compatible)
// =============================================================================

static const char* SHAPE_VERTEX_SHADER = R"(
#ifdef GL_ES
precision mediump float;
#endif
attribute vec2 a_position;
attribute vec4 a_color;
uniform mat4 u_projection;
varying vec4 v_color;

void main() {
    gl_Position = u_projection * vec4(a_position, 0.0, 1.0);
    v_color = a_color;
}
)";

static const char* SHAPE_FRAGMENT_SHADER = R"(
#ifdef GL_ES
precision mediump float;
#endif
varying vec4 v_color;

void main() {
    gl_FragColor = v_color;
}
)";

static const char* SPRITE_VERTEX_SHADER = R"(
#ifdef GL_ES
precision mediump float;
#endif
attribute vec2 a_position;
attribute vec4 a_color;
attribute vec2 a_texcoord;
uniform mat4 u_projection;
varying vec4 v_color;
varying vec2 v_texcoord;

void main() {
    gl_Position = u_projection * vec4(a_position, 0.0, 1.0);
    v_color = a_color;
    v_texcoord = a_texcoord;
}
)";

static const char* SPRITE_FRAGMENT_SHADER = R"(
#ifdef GL_ES
precision mediump float;
#endif
varying vec4 v_color;
varying vec2 v_texcoord;
uniform sampler2D u_texture;

void main() {
    gl_FragColor = texture2D(u_texture, v_texcoord) * v_color;
}
)";


// =============================================================================
// SDL2Renderer Implementation
// =============================================================================

SDL2Renderer& SDL2Renderer::getInstance() {
    static SDL2Renderer instance;
    return instance;
}

bool SDL2Renderer::init() {
    if (initialized_) return true;

    // Initialize SDL2 if not already done
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_AUDIO) < 0) {
        std::cerr << "SDL2Renderer: Failed to initialize SDL: " << SDL_GetError() << std::endl;
        return false;
    }

    // Initialize SDL2_mixer for audio (non-fatal if it fails)
    if (Mix_OpenAudio(44100, MIX_DEFAULT_FORMAT, 2, 2048) < 0) {
        std::cerr << "SDL2Renderer: Failed to initialize audio: " << Mix_GetError() << std::endl;
        std::cerr << "SDL2Renderer: Continuing without audio support" << std::endl;
    } else {
        Mix_AllocateChannels(16);
        Mix_ChannelFinished(Sound::onChannelFinished);
        std::cout << "SDL2Renderer: Audio initialized (16 channels, 44100 Hz)" << std::endl;
    }

    // Note: Shaders are initialized in initGL() after GL context is created

    // Set up initial projection matrix (identity)
    memset(projectionMatrix_, 0, sizeof(projectionMatrix_));
    projectionMatrix_[0] = 1.0f;
    projectionMatrix_[5] = 1.0f;
    projectionMatrix_[10] = 1.0f;
    projectionMatrix_[15] = 1.0f;

    initialized_ = true;
    return true;
}

bool SDL2Renderer::initGL() {
    if (glInitialized_) return true;

    // Initialize built-in shaders (requires active GL context). Fail-Early: if
    // they don't compile, the renderer is dead — do not mark GL initialized.
    if (!initBuiltinShaders()) {
        std::cerr << "SDL2Renderer: initGL aborted — built-in shaders unavailable" << std::endl;
        return false;
    }

    glInitialized_ = true;
    return true;
}

bool SDL2Renderer::initBuiltinShaders() {
    // Fail-Early: a renderer whose built-in programs did not compile is unusable
    // (every draw call would glUseProgram(0) and render nothing). Surface the
    // first failure with its InfoLog instead of limping on with a blank canvas.
    if (!compileAndLinkProgram(SHAPE_VERTEX_SHADER, SHAPE_FRAGMENT_SHADER, shapeProgram_)) {
        std::cerr << "SDL2Renderer: FATAL: built-in shape shader failed to compile:\n"
                  << lastShaderError_ << std::endl;
        return false;
    }
    if (!compileAndLinkProgram(SPRITE_VERTEX_SHADER, SPRITE_FRAGMENT_SHADER, spriteProgram_)) {
        std::cerr << "SDL2Renderer: FATAL: built-in sprite shader failed to compile:\n"
                  << lastShaderError_ << std::endl;
        return false;
    }
    return true;
}

unsigned int SDL2Renderer::compileShaderStage(unsigned int type, const char* source) {
    unsigned int shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);

    int success;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &success);
    if (!success) {
        char infoLog[512];
        glGetShaderInfoLog(shader, 512, nullptr, infoLog);
        lastShaderError_ = infoLog;
        std::cerr << "SDL2Renderer: Shader compilation failed: " << infoLog << std::endl;
        glDeleteShader(shader);
        return 0;
    }

    return shader;
}

bool SDL2Renderer::compileAndLinkProgram(const char* vertexSrc, const char* fragmentSrc, unsigned int& programOut) {
    lastShaderError_.clear();
    unsigned int vertexShader = compileShaderStage(GL_VERTEX_SHADER, vertexSrc);
    if (!vertexShader) return false;

    unsigned int fragmentShader = compileShaderStage(GL_FRAGMENT_SHADER, fragmentSrc);
    if (!fragmentShader) {
        glDeleteShader(vertexShader);
        return false;
    }

    unsigned int program = glCreateProgram();
    glAttachShader(program, vertexShader);
    glAttachShader(program, fragmentShader);

    // Bind attribute locations before linking
    glBindAttribLocation(program, 0, "a_position");
    glBindAttribLocation(program, 1, "a_color");
    glBindAttribLocation(program, 2, "a_texcoord");

    glLinkProgram(program);

    // Shaders can be deleted after linking
    glDeleteShader(vertexShader);
    glDeleteShader(fragmentShader);

    int success;
    glGetProgramiv(program, GL_LINK_STATUS, &success);
    if (!success) {
        char infoLog[512];
        glGetProgramInfoLog(program, 512, nullptr, infoLog);
        lastShaderError_ = infoLog;
        std::cerr << "SDL2Renderer: Program linking failed: " << infoLog << std::endl;
        glDeleteProgram(program);
        return false;
    }

    programOut = program;
    return true;
}

unsigned int SDL2Renderer::compileShader(const std::string& vertexSource, const std::string& fragmentSource) {
    unsigned int program = 0;
    if (compileAndLinkProgram(vertexSource.c_str(), fragmentSource.c_str(), program)) {
        return program;
    }
    return 0;
}

void SDL2Renderer::deleteShaderProgram(unsigned int programId) {
    if (programId) {
        glDeleteProgram(programId);
    }
}

unsigned int SDL2Renderer::createTexture(unsigned int width, unsigned int height, const unsigned char* pixels) {
    unsigned int textureId;
    glGenTextures(1, &textureId);
    glBindTexture(GL_TEXTURE_2D, textureId);

    // Set default texture parameters
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    // Upload pixel data (RGBA format)
    while (glGetError() != GL_NO_ERROR) {}  // drop errors left by earlier calls
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    if (glGetError() != GL_NO_ERROR) {  // #514: e.g. over GL_MAX_TEXTURE_SIZE
        glDeleteTextures(1, &textureId);
        return 0;
    }

    return textureId;
}

void SDL2Renderer::updateTexture(unsigned int textureId, unsigned int x, unsigned int y,
                                  unsigned int width, unsigned int height, const unsigned char* pixels) {
    glBindTexture(GL_TEXTURE_2D, textureId);
    glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
}

void SDL2Renderer::deleteTexture(unsigned int textureId) {
    if (textureId) {
        glDeleteTextures(1, &textureId);
    }
}

void SDL2Renderer::setTextureSmooth(unsigned int textureId, bool smooth) {
    glBindTexture(GL_TEXTURE_2D, textureId);
    GLint filter = smooth ? GL_LINEAR : GL_NEAREST;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
}

unsigned int SDL2Renderer::createFBO(unsigned int width, unsigned int height, unsigned int& colorTexture) {
    // Create color texture
    colorTexture = createTexture(width, height, nullptr);

    // Create FBO
    unsigned int fbo;
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);

    // Attach color texture
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colorTexture, 0);

    // Check completeness
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        std::cerr << "SDL2Renderer: FBO is not complete" << std::endl;
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDeleteFramebuffers(1, &fbo);
        deleteTexture(colorTexture);
        return 0;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return fbo;
}

void SDL2Renderer::deleteFBO(unsigned int fboId) {
    if (fboId) {
        glDeleteFramebuffers(1, &fboId);
    }
}

void SDL2Renderer::bindFBO(unsigned int fboId) {
    fboStack_.push_back(fboId);
    glBindFramebuffer(GL_FRAMEBUFFER, fboId);
}

void SDL2Renderer::unbindFBO() {
    if (!fboStack_.empty()) {
        fboStack_.pop_back();
    }
    unsigned int fbo = fboStack_.empty() ? 0 : fboStack_.back();
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
}

void SDL2Renderer::setProjection(float left, float right, float bottom, float top) {
    // Build orthographic projection matrix
    float near = -1.0f;
    float far = 1.0f;

    memset(projectionMatrix_, 0, sizeof(projectionMatrix_));
    projectionMatrix_[0] = 2.0f / (right - left);
    projectionMatrix_[5] = 2.0f / (top - bottom);
    projectionMatrix_[10] = -2.0f / (far - near);
    projectionMatrix_[12] = -(right + left) / (right - left);
    projectionMatrix_[13] = -(top + bottom) / (top - bottom);
    projectionMatrix_[14] = -(far + near) / (far - near);
    projectionMatrix_[15] = 1.0f;
}

void SDL2Renderer::clear(float r, float g, float b, float a) {
    glClearColor(r, g, b, a);
    glClear(GL_COLOR_BUFFER_BIT);
}

void SDL2Renderer::pushRenderState(unsigned int width, unsigned int height) {
    RenderState state;

    // Save current viewport
    glGetIntegerv(GL_VIEWPORT, state.viewport);

    // Save current projection
    memcpy(state.projection, projectionMatrix_, sizeof(projectionMatrix_));

    renderStateStack_.push_back(state);

    // Set new viewport and projection for FBO
    glViewport(0, 0, width, height);
    setProjection(0, static_cast<float>(width), static_cast<float>(height), 0);
}

void SDL2Renderer::popRenderState() {
    if (renderStateStack_.empty()) return;

    RenderState& state = renderStateStack_.back();

    // Restore viewport
    glViewport(state.viewport[0], state.viewport[1], state.viewport[2], state.viewport[3]);

    // Restore projection
    memcpy(projectionMatrix_, state.projection, sizeof(projectionMatrix_));

    renderStateStack_.pop_back();
}

static GLenum glBlendFactor(BlendMode::Factor f) {
    switch (f) {
        case BlendMode::Zero:             return GL_ZERO;
        case BlendMode::One:              return GL_ONE;
        case BlendMode::SrcColor:         return GL_SRC_COLOR;
        case BlendMode::OneMinusSrcColor: return GL_ONE_MINUS_SRC_COLOR;
        case BlendMode::DstColor:         return GL_DST_COLOR;
        case BlendMode::OneMinusDstColor: return GL_ONE_MINUS_DST_COLOR;
        case BlendMode::SrcAlpha:         return GL_SRC_ALPHA;
        case BlendMode::OneMinusSrcAlpha: return GL_ONE_MINUS_SRC_ALPHA;
        case BlendMode::DstAlpha:         return GL_DST_ALPHA;
        case BlendMode::OneMinusDstAlpha: return GL_ONE_MINUS_DST_ALPHA;
    }
    std::cerr << "SDL2Renderer: unknown blend factor " << static_cast<int>(f) << std::endl;
    std::abort();
}

static GLenum glBlendEquationFor(BlendMode::Equation e) {
    switch (e) {
        case BlendMode::Add:             return GL_FUNC_ADD;
        case BlendMode::Subtract:        return GL_FUNC_SUBTRACT;
        case BlendMode::ReverseSubtract: return GL_FUNC_REVERSE_SUBTRACT;
    }
    std::cerr << "SDL2Renderer: unknown blend equation " << static_cast<int>(e) << std::endl;
    std::abort();
}

// #562: separate colour/alpha factors and equations, as sf::BlendMode.
void SDL2Renderer::applyBlendMode(const BlendMode& b) {
    glBlendFuncSeparate(glBlendFactor(b.colorSrcFactor), glBlendFactor(b.colorDstFactor),
                        glBlendFactor(b.alphaSrcFactor), glBlendFactor(b.alphaDstFactor));
    glBlendEquationSeparate(glBlendEquationFor(b.colorEquation), glBlendEquationFor(b.alphaEquation));
}

void SDL2Renderer::drawTriangles(const float* vertices, size_t vertexCount,
                                  const float* colors, const float* texCoords,
                                  unsigned int textureId, ShaderType shaderType,
                                  unsigned int programOverride,
                                  const BlendMode& blend) {
    if (vertexCount == 0) return;

    // A user-supplied program (mcrfpy.Shader) wins over the built-in selection.
    unsigned int program;
    if (programOverride) {
        program = programOverride;
    } else {
        // Sprite, or Shape with a texture: the textured program.
        program = (shaderType == ShaderType::Sprite || textureId) ? spriteProgram_ : shapeProgram_;
    }
    glUseProgram(program);

    // Set projection uniform
    int projLoc = glGetUniformLocation(program, "u_projection");
    glUniformMatrix4fv(projLoc, 1, GL_FALSE, projectionMatrix_);

    // Enable blending
    glEnable(GL_BLEND);
    applyBlendMode(blend);

    // Set up vertex attributes
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, vertices);

    if (colors) {
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, 0, colors);
    }

    if (texCoords && textureId) {
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 0, texCoords);

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, textureId);
        int texLoc = glGetUniformLocation(program, "u_texture");
        glUniform1i(texLoc, 0);
    }

    // Draw
    glDrawArrays(GL_TRIANGLES, 0, vertexCount);

    // Clean up
    glDisableVertexAttribArray(0);
    if (colors) glDisableVertexAttribArray(1);
    if (texCoords && textureId) glDisableVertexAttribArray(2);
}

// =============================================================================
// sf::RenderWindow Implementation
// =============================================================================

RenderWindow::~RenderWindow() {
    close();
}

void RenderWindow::create(VideoMode mode, const std::string& title, uint32_t style) {
    // Close any existing window
    close();

    // Initialize SDL2 renderer
    if (!SDL2Renderer::getInstance().init()) {
        std::cerr << "RenderWindow: Failed to initialize SDL2Renderer" << std::endl;
        return;
    }

    // Set OpenGL attributes for ES2/WebGL compatibility
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
#ifdef __EMSCRIPTEN__
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
#else
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_COMPATIBILITY);
#endif
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);

    // Convert sf::Style to SDL window flags
    Uint32 sdlFlags = SDL_WINDOW_OPENGL | SDL_WINDOW_SHOWN;
    if (style & Style::Fullscreen) {
        sdlFlags |= SDL_WINDOW_FULLSCREEN;
    }
    if (style & Style::Resize) {
        sdlFlags |= SDL_WINDOW_RESIZABLE;
    }
    if (!(style & Style::Titlebar)) {
        sdlFlags |= SDL_WINDOW_BORDERLESS;
    }

#ifdef __EMSCRIPTEN__
    // For Emscripten, tell SDL2 which canvas element to use
    // SDL_HINT_EMSCRIPTEN_CANVAS_SELECTOR = "SDL_EMSCRIPTEN_CANVAS_SELECTOR"
    SDL_SetHint("SDL_EMSCRIPTEN_CANVAS_SELECTOR", "#canvas");

    // Set the canvas size explicitly before creating the window
    emscripten_set_canvas_element_size("#canvas", mode.width, mode.height);
#endif

    // Create window
    SDL_Window* window = SDL_CreateWindow(
        title.c_str(),
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        mode.width, mode.height,
        sdlFlags
    );

    if (!window) {
        std::cerr << "RenderWindow: Failed to create window: " << SDL_GetError() << std::endl;
        return;
    }

    // Create OpenGL context
    SDL_GLContext context = SDL_GL_CreateContext(window);
    if (!context) {
        std::cerr << "RenderWindow: Failed to create GL context: " << SDL_GetError() << std::endl;
        SDL_DestroyWindow(window);
        return;
    }

    sdlWindow_ = window;
    glContext_ = context;
    size_ = Vector2u(mode.width, mode.height);
    open_ = true;

#ifdef __EMSCRIPTEN__
    // Force canvas backing buffer size AFTER SDL window creation (SDL may have reset it)
    // CSS display size is controlled by the HTML shell template (fullscreen or layout-constrained)
    emscripten_set_canvas_element_size("#canvas", mode.width, mode.height);

    // Re-make context current after canvas resize
    SDL_GL_MakeCurrent(window, context);
#endif

    // Initialize OpenGL resources now that we have a context
    if (!SDL2Renderer::getInstance().initGL()) {
        std::cerr << "RenderWindow: Failed to initialize OpenGL resources" << std::endl;
    }

    // Set up OpenGL state
    glViewport(0, 0, mode.width, mode.height);
    SDL2Renderer::getInstance().setProjection(0, mode.width, mode.height, 0);

    // Enable blending for transparency
    glEnable(GL_BLEND);
    SDL2Renderer::getInstance().applyBlendMode(BlendAlpha);

    // Initial clear
    glClearColor(0.2f, 0.3f, 0.4f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    SDL_GL_SwapWindow(window);
}

void RenderWindow::close() {
    if (glContext_) {
        SDL_GL_DeleteContext(static_cast<SDL_GLContext>(glContext_));
        glContext_ = nullptr;
    }
    if (sdlWindow_) {
        SDL_DestroyWindow(static_cast<SDL_Window*>(sdlWindow_));
        sdlWindow_ = nullptr;
    }
    open_ = false;
}

void RenderWindow::clear(const Color& color) {
    SDL2Renderer::getInstance().clear(
        color.r / 255.0f,
        color.g / 255.0f,
        color.b / 255.0f,
        color.a / 255.0f
    );
}

void RenderWindow::display() {
    SDL_GL_SwapWindow(static_cast<SDL_Window*>(sdlWindow_));
}

void RenderWindow::setTitle(const std::string& title) {
    if (sdlWindow_) {
        SDL_SetWindowTitle(static_cast<SDL_Window*>(sdlWindow_), title.c_str());
    }
}

// #591: the window system's answer, read once when the window is created; after that the
// focus window events (translated to GainedFocus/LostFocus below) report the changes.
bool RenderWindow::hasFocus() const {
    return sdlWindow_ &&
           (SDL_GetWindowFlags(static_cast<SDL_Window*>(sdlWindow_)) & SDL_WINDOW_INPUT_FOCUS) != 0;
}

void RenderWindow::setFramerateLimit(unsigned int limit) {
    // SDL2 doesn't have built-in framerate limiting
    // We'd need to implement this manually with timing
    // For now, VSync is the recommended approach
}

void RenderWindow::setVerticalSyncEnabled(bool enabled) {
    SDL_GL_SetSwapInterval(enabled ? 1 : 0);
}

void RenderWindow::setVisible(bool visible) {
    if (sdlWindow_) {
        if (visible) {
            SDL_ShowWindow(static_cast<SDL_Window*>(sdlWindow_));
        } else {
            SDL_HideWindow(static_cast<SDL_Window*>(sdlWindow_));
        }
    }
}

void RenderWindow::setMouseCursorVisible(bool visible) {
    SDL_ShowCursor(visible ? SDL_ENABLE : SDL_DISABLE);
}

void RenderWindow::setMouseCursorGrabbed(bool grabbed) {
    if (sdlWindow_) {
        SDL_SetWindowGrab(static_cast<SDL_Window*>(sdlWindow_), grabbed ? SDL_TRUE : SDL_FALSE);
    }
}

void RenderWindow::setPosition(const Vector2i& position) {
    if (sdlWindow_) {
        SDL_SetWindowPosition(static_cast<SDL_Window*>(sdlWindow_), position.x, position.y);
    }
}

void RenderWindow::setSize(const Vector2u& size) {
    size_ = size;
    if (sdlWindow_) {
        SDL_SetWindowSize(static_cast<SDL_Window*>(sdlWindow_), size.x, size.y);
        glViewport(0, 0, size.x, size.y);
#ifdef __EMSCRIPTEN__
        emscripten_set_canvas_element_size("#canvas", size.x, size.y);
#endif
    }
}

// Event polling - translate SDL events to sf::Event
bool RenderWindow::pollEvent(Event& event) {
    if (g_pendingWheel.valid) {  // horizontal half of a diagonal scroll (#548)
        event.type = Event::MouseWheelScrolled;
        event.mouseWheelScroll.wheel = Mouse::HorizontalWheel;
        event.mouseWheelScroll.delta = g_pendingWheel.delta;
        event.mouseWheelScroll.x = g_pendingWheel.x;
        event.mouseWheelScroll.y = g_pendingWheel.y;
        g_pendingWheel.valid = false;
        return true;
    }
    if (!g_pendingText.empty()) {  // rest of a multi-code-point SDL_TEXTINPUT
        event.type = Event::TextEntered;
        event.text.unicode = g_pendingText.front();
        g_pendingText.pop_front();
        return true;
    }
    SDL_Event sdlEvent;
    while (SDL_PollEvent(&sdlEvent)) {
        if (translateSDLEvent(sdlEvent, event)) {
            return true;
        }
    }
    return false;
}

// =============================================================================
// VideoMode Implementation
// =============================================================================

VideoMode VideoMode::getDesktopMode() {
    SDL_DisplayMode mode;
    if (SDL_GetDesktopDisplayMode(0, &mode) == 0) {
        return VideoMode(mode.w, mode.h, SDL_BITSPERPIXEL(mode.format));
    }
    return VideoMode(1920, 1080, 32);
}

// =============================================================================
// Event Translation
// =============================================================================

static bool translateSDLEvent(const SDL_Event& sdlEvent, Event& sfEvent) {

    switch (sdlEvent.type) {
        case SDL_QUIT:
            sfEvent.type = Event::Closed;
            return true;

        case SDL_WINDOWEVENT:
            switch (sdlEvent.window.event) {
                case SDL_WINDOWEVENT_RESIZED:
                case SDL_WINDOWEVENT_SIZE_CHANGED:
                    sfEvent.type = Event::Resized;
                    sfEvent.size.width = sdlEvent.window.data1;
                    sfEvent.size.height = sdlEvent.window.data2;
                    return true;
                case SDL_WINDOWEVENT_FOCUS_GAINED:
                    sfEvent.type = Event::GainedFocus;
                    return true;
                case SDL_WINDOWEVENT_FOCUS_LOST:
                    sfEvent.type = Event::LostFocus;
                    return true;
                case SDL_WINDOWEVENT_ENTER:
                    sfEvent.type = Event::MouseEntered;
                    return true;
                case SDL_WINDOWEVENT_LEAVE:
                    sfEvent.type = Event::MouseLeft;
                    return true;
            }
            break;

        case SDL_KEYDOWN:
        case SDL_KEYUP:
            sfEvent.type = sdlEvent.type == SDL_KEYDOWN ? Event::KeyPressed : Event::KeyReleased;
            sfEvent.key.code = static_cast<Keyboard::Key>(sdlScancodeToSfKey(sdlEvent.key.keysym.scancode));
            sfEvent.key.alt = (sdlEvent.key.keysym.mod & KMOD_ALT) != 0;
            sfEvent.key.control = (sdlEvent.key.keysym.mod & KMOD_CTRL) != 0;
            sfEvent.key.shift = (sdlEvent.key.keysym.mod & KMOD_SHIFT) != 0;
            sfEvent.key.system = (sdlEvent.key.keysym.mod & KMOD_GUI) != 0;
            return true;

        case SDL_TEXTINPUT: {
            // One SDL_TEXTINPUT carries a whole UTF-8 string (an IME commit, a compose
            // result), but TextEntered is one code point. Decode all of them: the first
            // is returned now and the rest wait in g_pendingText, which pollEvent drains
            // before asking SDL for more. Malformed UTF-8 from SDL is a bug, not input:
            // drop the whole string rather than deliver U+FFFD as if it were typed. A
            // U+FFFD that SDL really sent (well-formed) is ordinary input and is delivered.
            const std::string text(sdlEvent.text.text);
            std::vector<uint32_t> cps;
            for (size_t i = 0; i < text.size();) {
                bool malformed;
                const uint32_t cp = mcrf::utf8::next_codepoint(text, i, &malformed);
                if (malformed) return false;
                cps.push_back(cp);
            }
            if (cps.empty()) return false;
            for (size_t k = 1; k < cps.size(); ++k) g_pendingText.push_back(cps[k]);
            sfEvent.type = Event::TextEntered;
            sfEvent.text.unicode = cps[0];
            return true;
        }

        case SDL_MOUSEMOTION:
            sfEvent.type = Event::MouseMoved;
            sfEvent.mouseMove.x = sdlEvent.motion.x;
            sfEvent.mouseMove.y = sdlEvent.motion.y;
            return true;

        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEBUTTONUP: {
            int sfButton = sdlButtonToSfButton(sdlEvent.button.button);
            // Fail-Early: drop unrecognized buttons rather than dispatch a fake
            // click (sdlButtonToSfButton returns ButtonCount for unknown ids).
            if (sfButton == Mouse::ButtonCount) return false;
            sfEvent.type = sdlEvent.type == SDL_MOUSEBUTTONDOWN ? Event::MouseButtonPressed : Event::MouseButtonReleased;
            sfEvent.mouseButton.button = static_cast<Mouse::Button>(sfButton);
            sfEvent.mouseButton.x = sdlEvent.button.x;
            sfEvent.mouseButton.y = sdlEvent.button.y;
            return true;
        }

        case SDL_MOUSEWHEEL: {
            // #548: a scroll with both components is two events, vertical first. SDL's
            // wheel.x is positive to the right; the engine (SFML) convention is positive =
            // left, so it is negated. #730 (review S10): the precise (float) deltas, so a
            // touchpad's fractions of a notch reach on_scroll as they do on desktop SFML.
            // An all-zero wheel event carries nothing.
            const float wy = sdlEvent.wheel.preciseY;
            const float wx = sdlEvent.wheel.preciseX;
            if (wx == 0.f && wy == 0.f) return false;
            int mx, my;
            SDL_GetMouseState(&mx, &my);
            sfEvent.type = Event::MouseWheelScrolled;
            sfEvent.mouseWheelScroll.x = mx;
            sfEvent.mouseWheelScroll.y = my;
            if (wy != 0.f) {
                sfEvent.mouseWheelScroll.wheel = Mouse::VerticalWheel;
                sfEvent.mouseWheelScroll.delta = wy;
                if (wx != 0.f) {
                    g_pendingWheel = {true, -wx, mx, my};
                }
            } else {
                sfEvent.mouseWheelScroll.wheel = Mouse::HorizontalWheel;
                sfEvent.mouseWheelScroll.delta = -wx;
            }
            return true;
        }
    }

    return false;
}

// =============================================================================
// Keyboard/Mouse Implementation
// =============================================================================

static int sdlScancodeToSfKey(int sdlScancode) {
    // Simplified mapping - covers most common keys
    switch (sdlScancode) {
        case SDL_SCANCODE_A: return Keyboard::A;
        case SDL_SCANCODE_B: return Keyboard::B;
        case SDL_SCANCODE_C: return Keyboard::C;
        case SDL_SCANCODE_D: return Keyboard::D;
        case SDL_SCANCODE_E: return Keyboard::E;
        case SDL_SCANCODE_F: return Keyboard::F;
        case SDL_SCANCODE_G: return Keyboard::G;
        case SDL_SCANCODE_H: return Keyboard::H;
        case SDL_SCANCODE_I: return Keyboard::I;
        case SDL_SCANCODE_J: return Keyboard::J;
        case SDL_SCANCODE_K: return Keyboard::K;
        case SDL_SCANCODE_L: return Keyboard::L;
        case SDL_SCANCODE_M: return Keyboard::M;
        case SDL_SCANCODE_N: return Keyboard::N;
        case SDL_SCANCODE_O: return Keyboard::O;
        case SDL_SCANCODE_P: return Keyboard::P;
        case SDL_SCANCODE_Q: return Keyboard::Q;
        case SDL_SCANCODE_R: return Keyboard::R;
        case SDL_SCANCODE_S: return Keyboard::S;
        case SDL_SCANCODE_T: return Keyboard::T;
        case SDL_SCANCODE_U: return Keyboard::U;
        case SDL_SCANCODE_V: return Keyboard::V;
        case SDL_SCANCODE_W: return Keyboard::W;
        case SDL_SCANCODE_X: return Keyboard::X;
        case SDL_SCANCODE_Y: return Keyboard::Y;
        case SDL_SCANCODE_Z: return Keyboard::Z;
        case SDL_SCANCODE_0: return Keyboard::Num0;
        case SDL_SCANCODE_1: return Keyboard::Num1;
        case SDL_SCANCODE_2: return Keyboard::Num2;
        case SDL_SCANCODE_3: return Keyboard::Num3;
        case SDL_SCANCODE_4: return Keyboard::Num4;
        case SDL_SCANCODE_5: return Keyboard::Num5;
        case SDL_SCANCODE_6: return Keyboard::Num6;
        case SDL_SCANCODE_7: return Keyboard::Num7;
        case SDL_SCANCODE_8: return Keyboard::Num8;
        case SDL_SCANCODE_9: return Keyboard::Num9;
        case SDL_SCANCODE_ESCAPE: return Keyboard::Escape;
        case SDL_SCANCODE_LCTRL: return Keyboard::LControl;
        case SDL_SCANCODE_LSHIFT: return Keyboard::LShift;
        case SDL_SCANCODE_LALT: return Keyboard::LAlt;
        case SDL_SCANCODE_LGUI: return Keyboard::LSystem;
        case SDL_SCANCODE_RCTRL: return Keyboard::RControl;
        case SDL_SCANCODE_RSHIFT: return Keyboard::RShift;
        case SDL_SCANCODE_RALT: return Keyboard::RAlt;
        case SDL_SCANCODE_RGUI: return Keyboard::RSystem;
        case SDL_SCANCODE_MENU: return Keyboard::Menu;
        // Punctuation and symbols
        case SDL_SCANCODE_LEFTBRACKET: return Keyboard::LBracket;
        case SDL_SCANCODE_RIGHTBRACKET: return Keyboard::RBracket;
        case SDL_SCANCODE_SEMICOLON: return Keyboard::Semicolon;
        case SDL_SCANCODE_COMMA: return Keyboard::Comma;
        case SDL_SCANCODE_PERIOD: return Keyboard::Period;
        case SDL_SCANCODE_APOSTROPHE: return Keyboard::Apostrophe;
        case SDL_SCANCODE_SLASH: return Keyboard::Slash;
        case SDL_SCANCODE_BACKSLASH: return Keyboard::Backslash;
        case SDL_SCANCODE_GRAVE: return Keyboard::Grave;
        case SDL_SCANCODE_EQUALS: return Keyboard::Equal;
        case SDL_SCANCODE_MINUS: return Keyboard::Hyphen;
        case SDL_SCANCODE_SPACE: return Keyboard::Space;
        case SDL_SCANCODE_RETURN: return Keyboard::Enter;
        case SDL_SCANCODE_BACKSPACE: return Keyboard::Backspace;
        case SDL_SCANCODE_TAB: return Keyboard::Tab;
        // Navigation
        case SDL_SCANCODE_PAGEUP: return Keyboard::PageUp;
        case SDL_SCANCODE_PAGEDOWN: return Keyboard::PageDown;
        case SDL_SCANCODE_END: return Keyboard::End;
        case SDL_SCANCODE_HOME: return Keyboard::Home;
        case SDL_SCANCODE_INSERT: return Keyboard::Insert;
        case SDL_SCANCODE_DELETE: return Keyboard::Delete;
        case SDL_SCANCODE_LEFT: return Keyboard::Left;
        case SDL_SCANCODE_RIGHT: return Keyboard::Right;
        case SDL_SCANCODE_UP: return Keyboard::Up;
        case SDL_SCANCODE_DOWN: return Keyboard::Down;
        // Numpad
        case SDL_SCANCODE_KP_0: return Keyboard::Numpad0;
        case SDL_SCANCODE_KP_1: return Keyboard::Numpad1;
        case SDL_SCANCODE_KP_2: return Keyboard::Numpad2;
        case SDL_SCANCODE_KP_3: return Keyboard::Numpad3;
        case SDL_SCANCODE_KP_4: return Keyboard::Numpad4;
        case SDL_SCANCODE_KP_5: return Keyboard::Numpad5;
        case SDL_SCANCODE_KP_6: return Keyboard::Numpad6;
        case SDL_SCANCODE_KP_7: return Keyboard::Numpad7;
        case SDL_SCANCODE_KP_8: return Keyboard::Numpad8;
        case SDL_SCANCODE_KP_9: return Keyboard::Numpad9;
        case SDL_SCANCODE_KP_PLUS: return Keyboard::Add;
        case SDL_SCANCODE_KP_MINUS: return Keyboard::Subtract;
        case SDL_SCANCODE_KP_MULTIPLY: return Keyboard::Multiply;
        case SDL_SCANCODE_KP_DIVIDE: return Keyboard::Divide;
        // Function keys
        case SDL_SCANCODE_F1: return Keyboard::F1;
        case SDL_SCANCODE_F2: return Keyboard::F2;
        case SDL_SCANCODE_F3: return Keyboard::F3;
        case SDL_SCANCODE_F4: return Keyboard::F4;
        case SDL_SCANCODE_F5: return Keyboard::F5;
        case SDL_SCANCODE_F6: return Keyboard::F6;
        case SDL_SCANCODE_F7: return Keyboard::F7;
        case SDL_SCANCODE_F8: return Keyboard::F8;
        case SDL_SCANCODE_F9: return Keyboard::F9;
        case SDL_SCANCODE_F10: return Keyboard::F10;
        case SDL_SCANCODE_F11: return Keyboard::F11;
        case SDL_SCANCODE_F12: return Keyboard::F12;
        case SDL_SCANCODE_F13: return Keyboard::F13;
        case SDL_SCANCODE_F14: return Keyboard::F14;
        case SDL_SCANCODE_F15: return Keyboard::F15;
        case SDL_SCANCODE_PAUSE: return Keyboard::Pause;
        default: return Keyboard::Unknown;
    }
}

static int sfKeyToSdlScancode(int sfKey) {
    switch (sfKey) {
        case Keyboard::A: return SDL_SCANCODE_A;
        case Keyboard::B: return SDL_SCANCODE_B;
        case Keyboard::C: return SDL_SCANCODE_C;
        case Keyboard::D: return SDL_SCANCODE_D;
        case Keyboard::E: return SDL_SCANCODE_E;
        case Keyboard::F: return SDL_SCANCODE_F;
        case Keyboard::G: return SDL_SCANCODE_G;
        case Keyboard::H: return SDL_SCANCODE_H;
        case Keyboard::I: return SDL_SCANCODE_I;
        case Keyboard::J: return SDL_SCANCODE_J;
        case Keyboard::K: return SDL_SCANCODE_K;
        case Keyboard::L: return SDL_SCANCODE_L;
        case Keyboard::M: return SDL_SCANCODE_M;
        case Keyboard::N: return SDL_SCANCODE_N;
        case Keyboard::O: return SDL_SCANCODE_O;
        case Keyboard::P: return SDL_SCANCODE_P;
        case Keyboard::Q: return SDL_SCANCODE_Q;
        case Keyboard::R: return SDL_SCANCODE_R;
        case Keyboard::S: return SDL_SCANCODE_S;
        case Keyboard::T: return SDL_SCANCODE_T;
        case Keyboard::U: return SDL_SCANCODE_U;
        case Keyboard::V: return SDL_SCANCODE_V;
        case Keyboard::W: return SDL_SCANCODE_W;
        case Keyboard::X: return SDL_SCANCODE_X;
        case Keyboard::Y: return SDL_SCANCODE_Y;
        case Keyboard::Z: return SDL_SCANCODE_Z;
        case Keyboard::Num0: return SDL_SCANCODE_0;
        case Keyboard::Num1: return SDL_SCANCODE_1;
        case Keyboard::Num2: return SDL_SCANCODE_2;
        case Keyboard::Num3: return SDL_SCANCODE_3;
        case Keyboard::Num4: return SDL_SCANCODE_4;
        case Keyboard::Num5: return SDL_SCANCODE_5;
        case Keyboard::Num6: return SDL_SCANCODE_6;
        case Keyboard::Num7: return SDL_SCANCODE_7;
        case Keyboard::Num8: return SDL_SCANCODE_8;
        case Keyboard::Num9: return SDL_SCANCODE_9;
        case Keyboard::Escape: return SDL_SCANCODE_ESCAPE;
        case Keyboard::LControl: return SDL_SCANCODE_LCTRL;
        case Keyboard::LShift: return SDL_SCANCODE_LSHIFT;
        case Keyboard::LAlt: return SDL_SCANCODE_LALT;
        case Keyboard::LSystem: return SDL_SCANCODE_LGUI;
        case Keyboard::RControl: return SDL_SCANCODE_RCTRL;
        case Keyboard::RShift: return SDL_SCANCODE_RSHIFT;
        case Keyboard::RAlt: return SDL_SCANCODE_RALT;
        case Keyboard::RSystem: return SDL_SCANCODE_RGUI;
        case Keyboard::Menu: return SDL_SCANCODE_MENU;
        case Keyboard::LBracket: return SDL_SCANCODE_LEFTBRACKET;
        case Keyboard::RBracket: return SDL_SCANCODE_RIGHTBRACKET;
        case Keyboard::Semicolon: return SDL_SCANCODE_SEMICOLON;
        case Keyboard::Comma: return SDL_SCANCODE_COMMA;
        case Keyboard::Period: return SDL_SCANCODE_PERIOD;
        case Keyboard::Apostrophe: return SDL_SCANCODE_APOSTROPHE;
        case Keyboard::Slash: return SDL_SCANCODE_SLASH;
        case Keyboard::Backslash: return SDL_SCANCODE_BACKSLASH;
        case Keyboard::Grave: return SDL_SCANCODE_GRAVE;
        case Keyboard::Equal: return SDL_SCANCODE_EQUALS;
        case Keyboard::Hyphen: return SDL_SCANCODE_MINUS;
        case Keyboard::Space: return SDL_SCANCODE_SPACE;
        case Keyboard::Enter: return SDL_SCANCODE_RETURN;
        case Keyboard::Backspace: return SDL_SCANCODE_BACKSPACE;
        case Keyboard::Tab: return SDL_SCANCODE_TAB;
        case Keyboard::PageUp: return SDL_SCANCODE_PAGEUP;
        case Keyboard::PageDown: return SDL_SCANCODE_PAGEDOWN;
        case Keyboard::End: return SDL_SCANCODE_END;
        case Keyboard::Home: return SDL_SCANCODE_HOME;
        case Keyboard::Insert: return SDL_SCANCODE_INSERT;
        case Keyboard::Delete: return SDL_SCANCODE_DELETE;
        case Keyboard::Left: return SDL_SCANCODE_LEFT;
        case Keyboard::Right: return SDL_SCANCODE_RIGHT;
        case Keyboard::Up: return SDL_SCANCODE_UP;
        case Keyboard::Down: return SDL_SCANCODE_DOWN;
        case Keyboard::Numpad0: return SDL_SCANCODE_KP_0;
        case Keyboard::Numpad1: return SDL_SCANCODE_KP_1;
        case Keyboard::Numpad2: return SDL_SCANCODE_KP_2;
        case Keyboard::Numpad3: return SDL_SCANCODE_KP_3;
        case Keyboard::Numpad4: return SDL_SCANCODE_KP_4;
        case Keyboard::Numpad5: return SDL_SCANCODE_KP_5;
        case Keyboard::Numpad6: return SDL_SCANCODE_KP_6;
        case Keyboard::Numpad7: return SDL_SCANCODE_KP_7;
        case Keyboard::Numpad8: return SDL_SCANCODE_KP_8;
        case Keyboard::Numpad9: return SDL_SCANCODE_KP_9;
        case Keyboard::Add: return SDL_SCANCODE_KP_PLUS;
        case Keyboard::Subtract: return SDL_SCANCODE_KP_MINUS;
        case Keyboard::Multiply: return SDL_SCANCODE_KP_MULTIPLY;
        case Keyboard::Divide: return SDL_SCANCODE_KP_DIVIDE;
        case Keyboard::F1: return SDL_SCANCODE_F1;
        case Keyboard::F2: return SDL_SCANCODE_F2;
        case Keyboard::F3: return SDL_SCANCODE_F3;
        case Keyboard::F4: return SDL_SCANCODE_F4;
        case Keyboard::F5: return SDL_SCANCODE_F5;
        case Keyboard::F6: return SDL_SCANCODE_F6;
        case Keyboard::F7: return SDL_SCANCODE_F7;
        case Keyboard::F8: return SDL_SCANCODE_F8;
        case Keyboard::F9: return SDL_SCANCODE_F9;
        case Keyboard::F10: return SDL_SCANCODE_F10;
        case Keyboard::F11: return SDL_SCANCODE_F11;
        case Keyboard::F12: return SDL_SCANCODE_F12;
        case Keyboard::F13: return SDL_SCANCODE_F13;
        case Keyboard::F14: return SDL_SCANCODE_F14;
        case Keyboard::F15: return SDL_SCANCODE_F15;
        case Keyboard::Pause: return SDL_SCANCODE_PAUSE;
        default: return SDL_SCANCODE_UNKNOWN;
    }
}

static int sdlButtonToSfButton(int sdlButton) {
    switch (sdlButton) {
        case SDL_BUTTON_LEFT: return Mouse::Left;
        case SDL_BUTTON_RIGHT: return Mouse::Right;
        case SDL_BUTTON_MIDDLE: return Mouse::Middle;
        case SDL_BUTTON_X1: return Mouse::XButton1;
        case SDL_BUTTON_X2: return Mouse::XButton2;
        // Fail-Early: an unknown button id must not silently masquerade as a LEFT
        // click. ButtonCount is the out-of-range sentinel callers can reject.
        default: return Mouse::ButtonCount;
    }
}

static int sfButtonToSdlButton(int sfButton) {
    switch (sfButton) {
        case Mouse::Left: return SDL_BUTTON_LEFT;
        case Mouse::Right: return SDL_BUTTON_RIGHT;
        case Mouse::Middle: return SDL_BUTTON_MIDDLE;
        case Mouse::XButton1: return SDL_BUTTON_X1;
        case Mouse::XButton2: return SDL_BUTTON_X2;
        default: return SDL_BUTTON_LEFT;
    }
}

bool Keyboard::isKeyPressed(Key key) {
    const Uint8* state = SDL_GetKeyboardState(nullptr);
    int scancode = sfKeyToSdlScancode(key);
    return scancode != SDL_SCANCODE_UNKNOWN && state[scancode];
}

bool Mouse::isButtonPressed(Button button) {
    Uint32 state = SDL_GetMouseState(nullptr, nullptr);
    return state & SDL_BUTTON(sfButtonToSdlButton(button));
}

// =============================================================================
// RenderTarget Implementation
// =============================================================================

void RenderTarget::clear(const Color& color) {
    SDL2Renderer::getInstance().clear(
        color.r / 255.0f,
        color.g / 255.0f,
        color.b / 255.0f,
        color.a / 255.0f
    );
}

// RenderTarget::draw(const Vertex*, ...) is defined below, after Texture (it reads the
// texture's size and orientation).

void RenderTarget::setView(const View& view) {
    // Apply the view's viewport (normalized 0-1 coords) to OpenGL
    auto vp = view.getViewport();
    int px = static_cast<int>(vp.left * size_.x);
    // OpenGL viewport origin is bottom-left, SFML is top-left
    int py = static_cast<int>((1.0f - vp.top - vp.height) * size_.y);
    int pw = static_cast<int>(vp.width * size_.x);
    int ph = static_cast<int>(vp.height * size_.y);
    glViewport(px, py, pw, ph);

    // Set projection to map view center/size to the viewport
    auto center = view.getCenter();
    auto sz = view.getSize();
    float left = center.x - sz.x / 2.0f;
    float right = center.x + sz.x / 2.0f;
    float top = center.y - sz.y / 2.0f;
    float bottom = center.y + sz.y / 2.0f;
    SDL2Renderer::getInstance().setProjection(left, right, bottom, top);
}

// =============================================================================
// RenderTexture Implementation
// =============================================================================

RenderTexture::~RenderTexture() {
    if (fboId_) {
        SDL2Renderer::getInstance().deleteFBO(fboId_);
    }
}

bool RenderTexture::create(unsigned int width, unsigned int height) {
    size_ = Vector2u(width, height);

    unsigned int colorTexture = 0;
    fboId_ = SDL2Renderer::getInstance().createFBO(width, height, colorTexture);

    if (!fboId_) {
        return false;
    }

    // Set up internal texture to point to FBO color attachment
    texture_.setNativeHandle(colorTexture);
    texture_.setSize(width, height);  // draw() normalises texture coordinates by it
    texture_.setFlippedY(true);       // FBO textures are Y-flipped in OpenGL

    return true;
}

void RenderTexture::clear(const Color& color) {
    SDL2Renderer::getInstance().bindFBO(fboId_);
    SDL2Renderer::getInstance().pushRenderState(size_.x, size_.y);
    RenderTarget::clear(color);
}

void RenderTexture::bindForDrawing() {
    SDL2Renderer::getInstance().bindFBO(fboId_);
    SDL2Renderer::getInstance().pushRenderState(size_.x, size_.y);
}

void RenderTexture::display() {
    SDL2Renderer::getInstance().popRenderState();
    SDL2Renderer::getInstance().unbindFBO();
}

// =============================================================================
// Texture Implementation
// =============================================================================

Texture::~Texture() {
    if (textureId_) {
        SDL2Renderer::getInstance().deleteTexture(textureId_);
    }
}

bool Texture::create(unsigned int width, unsigned int height) {
    if (textureId_) {
        SDL2Renderer::getInstance().deleteTexture(textureId_);
    }
    size_ = Vector2u(width, height);
    textureId_ = SDL2Renderer::getInstance().createTexture(width, height, nullptr);
    return textureId_ != 0;
}

unsigned int Texture::getMaximumSize() {
    GLint size = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &size);
    return size > 0 ? (unsigned int)size : 0;
}

void Texture::setSmooth(bool smooth) {
    if (textureId_) {
        SDL2Renderer::getInstance().setTextureSmooth(textureId_, smooth);
    }
}

Image Texture::copyToImage() const {
    Image img;
    img.create(size_.x, size_.y, Color(0, 0, 0));

    if (!textureId_ || size_.x == 0 || size_.y == 0) {
        return img;
    }

    // OpenGL ES 2 / WebGL doesn't have glGetTexImage.
    // Workaround: attach the texture to a temporary FBO and use glReadPixels.
    GLuint fbo = 0;
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, textureId_, 0);

    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) {
        // Read RGBA pixels from the framebuffer
        std::vector<Uint8> pixels(size_.x * size_.y * 4);
        glReadPixels(0, 0, size_.x, size_.y, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());

        // For normal textures (created and updated top row first), glReadPixels
        // returns rows in the same order they were uploaded — no flip needed.
        // For FBO/RenderTexture textures (flippedY_), GL renders bottom-to-top,
        // so readback is scene-bottom first — flip to get conventional top-to-bottom.
        if (flippedY_) {
            const unsigned int rowBytes = size_.x * 4;
            std::vector<Uint8> rowBuf(rowBytes);
            for (unsigned int y = 0; y < size_.y / 2; ++y) {
                unsigned int opposite = size_.y - 1 - y;
                std::memcpy(rowBuf.data(),               &pixels[y * rowBytes],        rowBytes);
                std::memcpy(&pixels[y * rowBytes],        &pixels[opposite * rowBytes], rowBytes);
                std::memcpy(&pixels[opposite * rowBytes], rowBuf.data(),               rowBytes);
            }
        }

        img.create(size_.x, size_.y, pixels.data());
    }

    // Restore previous framebuffer binding
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo);

    return img;
}

void Texture::update(const Uint8* pixels, unsigned int width, unsigned int height, unsigned int x, unsigned int y) {
    if (textureId_ && pixels) {
        SDL2Renderer::getInstance().updateTexture(textureId_, x, y, width, height, pixels);
    }
}

// =============================================================================
// RenderTarget::draw
// =============================================================================

void RenderTarget::draw(const Vertex* vertices, size_t vertexCount, PrimitiveType type, const RenderStates& states) {
    if (!vertices || vertexCount == 0) return;

    // A custom mcrfpy.Shader set on this drawable overrides the built-in program.
    unsigned int userProgram = (states.shader && states.shader->isLoaded())
        ? states.shader->getNativeHandle() : 0;

    // Flat position / colour / texcoord arrays of the triangles (a strip is unrolled)
    std::vector<float> positions;
    std::vector<float> colors;
    std::vector<float> texcoords;

    auto addVertex = [&](const Vertex& v) {
        Vector2f p = states.transform.transformPoint(v.position);
        positions.push_back(p.x);
        positions.push_back(p.y);
        colors.push_back(v.color.r / 255.0f);
        colors.push_back(v.color.g / 255.0f);
        colors.push_back(v.color.b / 255.0f);
        colors.push_back(v.color.a / 255.0f);
        texcoords.push_back(v.texCoords.x);
        texcoords.push_back(v.texCoords.y);
    };

    switch (type) {
        case Triangles:
            // Already in triangle format
            for (size_t i = 0; i < vertexCount; ++i) {
                addVertex(vertices[i]);
            }
            break;

        case TriangleStrip:
            // Convert strip to triangles
            if (vertexCount >= 3) {
                for (size_t i = 0; i < vertexCount - 2; ++i) {
                    if (i % 2 == 0) {
                        addVertex(vertices[i]);
                        addVertex(vertices[i + 1]);
                        addVertex(vertices[i + 2]);
                    } else {
                        // Flip winding for odd triangles
                        addVertex(vertices[i + 1]);
                        addVertex(vertices[i]);
                        addVertex(vertices[i + 2]);
                    }
                }
            }
            break;
    }

    if (positions.empty()) return;

    // #539: a textured array (states.texture, as in SFML). Texture coordinates arrive in
    // pixels and are normalised here; a RenderTexture's texture is stored bottom-up.
    const Texture* tex = states.texture;
    if (tex && tex->getNativeHandle() && tex->getSize().x > 0 && tex->getSize().y > 0) {
        const float tw = static_cast<float>(tex->getSize().x);
        const float th = static_cast<float>(tex->getSize().y);
        const bool flip = tex->isFlippedY();
        for (size_t i = 0; i + 1 < texcoords.size(); i += 2) {
            texcoords[i] /= tw;
            texcoords[i + 1] /= th;
            if (flip) texcoords[i + 1] = 1.0f - texcoords[i + 1];
        }
        SDL2Renderer::getInstance().drawTriangles(
            positions.data(), positions.size() / 2,
            colors.data(), texcoords.data(), tex->getNativeHandle(),
            SDL2Renderer::ShaderType::Sprite, userProgram, states.blendMode
        );
        return;
    }

    // Use shape shader (no texture), or the drawable's custom shader
    SDL2Renderer::getInstance().drawTriangles(
        positions.data(), positions.size() / 2,
        colors.data(), nullptr, 0, SDL2Renderer::ShaderType::Shape, userProgram, states.blendMode
    );
}

// =============================================================================
// Shader Implementation
// =============================================================================

Shader::~Shader() {
    if (programId_) {
        SDL2Renderer::getInstance().deleteShaderProgram(programId_);
    }
}

bool Shader::loadFromMemory(const std::string& shader, Type type) {
    if (type != Fragment) {
        // Only fragment shaders are supported under GL ES 2 here. Vertex and the
        // (impossible-in-ES2) Geometry stage are rejected with a clear reason.
        err() << "SDL2/WebGL backend: only fragment shaders are supported "
                 "(loadFromMemory got a "
              << (type == Vertex ? "Vertex" : "Geometry")
              << " shader). Provide fragment source with Shader::Fragment.";
        loaded_ = false;
        return false;
    }

    // WebGL GLSL ES 1.00 requires an explicit float precision qualifier in the
    // fragment stage. Inject a guarded default when the author didn't declare
    // one, so ES-valid shaders that omit precision still compile. (This does not
    // translate desktop-only constructs like gl_TexCoord / a `texture` sampler —
    // shaders must target the built-in contract: sample u_texture, read
    // v_texcoord / v_color. See docs/renderer-parity-investigation.md.)
    std::string fragSrc = shader;
    if (fragSrc.find("precision ") == std::string::npos) {
        fragSrc = "#ifdef GL_ES\nprecision mediump float;\n#endif\n" + fragSrc;
    }

    const std::string defaultVertex = R"(
        attribute vec2 a_position;
        attribute vec4 a_color;
        attribute vec2 a_texcoord;
        uniform mat4 u_projection;
        varying vec4 v_color;
        varying vec2 v_texcoord;
        void main() {
            gl_Position = u_projection * vec4(a_position, 0.0, 1.0);
            v_color = a_color;
            v_texcoord = a_texcoord;
        }
    )";
    locations_.clear();
    programId_ = SDL2Renderer::getInstance().compileShader(defaultVertex, fragSrc);
    loaded_ = programId_ != 0;
    if (!loaded_) {
        // Surface the actual GL InfoLog so the Python binding can raise it
        // (PyShader::init already prefixes "Shader compilation failed:").
        err() << SDL2Renderer::getInstance().getLastShaderError();
    }
    return loaded_;
}

int Shader::location(const std::string& name) {
    auto it = locations_.find(name);
    if (it != locations_.end()) return it->second;
    const int loc = glGetUniformLocation(programId_, name.c_str());
    locations_.emplace(name, loc);
    return loc;
}

void Shader::setUniform(const std::string& name, float x) {
    if (programId_) {
        glUseProgram(programId_);
        int loc = location(name);
        if (loc >= 0) glUniform1f(loc, x);
    }
}

void Shader::setUniform(const std::string& name, const Glsl::Vec2& v) {
    if (programId_) {
        glUseProgram(programId_);
        int loc = location(name);
        if (loc >= 0) glUniform2f(loc, v.x, v.y);
    }
}

void Shader::setUniform(const std::string& name, const Glsl::Vec3& v) {
    if (programId_) {
        glUseProgram(programId_);
        int loc = location(name);
        if (loc >= 0) glUniform3f(loc, v.x, v.y, v.z);
    }
}

void Shader::setUniform(const std::string& name, const Glsl::Vec4& v) {
    if (programId_) {
        glUseProgram(programId_);
        int loc = location(name);
        if (loc >= 0) glUniform4f(loc, v.x, v.y, v.z, v.w);
    }
}

void Shader::setUniform(const std::string& name, CurrentTextureType) {
    // Handled during draw
}

bool Shader::isAvailable() {
    return SDL2Renderer::getInstance().isInitialized();
}

} // namespace sf

#endif // MCRF_SDL2