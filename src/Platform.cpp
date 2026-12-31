#define STB_IMAGE_IMPLEMENTATION
#include "../include/Platform.hpp"

#include <imgui.h>
#include <imgui_impl_opengl3.h>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <stb_image.h>
#include <png.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cfloat>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace bb
{

const Color Color::Black{0, 0, 0};
const Color Color::Blue{0, 0, 255};
const Color Color::Green{0, 255, 0};
const Color Color::Red{255, 0, 0};
const Color Color::Transparent{0, 0, 0, 0};
const Color Color::White{255, 255, 255};
const Color Color::Yellow{255, 255, 0};

namespace
{
#ifdef __EMSCRIPTEN__
    constexpr const char* glsl_version = "#version 300 es\n";
    constexpr const char* fragment_precision = "precision mediump float;\n";
#else
    constexpr const char* glsl_version = "#version 330 core\n";
    constexpr const char* fragment_precision = "";
#endif
    bool gl_ready = false;

    struct RendererState
    {
        GLuint default_program = 0;
        GLuint vao = 0;
        GLuint vbo = 0;
    };

    RendererState& rendererState()
    {
        static RendererState state;
        return state;
    }

    std::vector<SDL_Joystick*> joystick_devices;

    void initializeSDL()
    {
        constexpr Uint32 required = SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_JOYSTICK |
                                    SDL_INIT_GAMECONTROLLER | SDL_INIT_TIMER;
        const Uint32 initialized = SDL_WasInit(0);
        const Uint32 missing = required & ~initialized;
        if(initialized == 0)
            SDL_SetMainReady();
        const int result = initialized == 0 ? SDL_Init(required)
                         : missing != 0 ? SDL_InitSubSystem(missing) : 0;
        if(result != 0)
            throw std::runtime_error(std::string("SDL initialization failed: ") + SDL_GetError());
    }

    GLuint compileShader(GLenum type, const std::string& source, const std::string& path)
    {
        GLuint shader = glCreateShader(type);
        const char* text = source.c_str();
        glShaderSource(shader, 1, &text, nullptr);
        glCompileShader(shader);

        GLint compiled = GL_FALSE;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
        if(compiled == GL_TRUE) return shader;

        GLint length = 0;
        glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &length);
        std::string log(static_cast<std::size_t>(std::max(length, 1)), '\0');
        glGetShaderInfoLog(shader, length, nullptr, log.data());
        std::cerr << "[OpenGL] shader compile failed (" << path << "):\n" << log << '\n';
        glDeleteShader(shader);
        return 0;
    }

    GLuint linkProgram(GLuint vertex, GLuint fragment, const std::string& path)
    {
        GLuint program = glCreateProgram();
        glAttachShader(program, vertex);
        glAttachShader(program, fragment);
        glLinkProgram(program);

        GLint linked = GL_FALSE;
        glGetProgramiv(program, GL_LINK_STATUS, &linked);
        if(linked == GL_TRUE)
        {
            glDetachShader(program, vertex);
            glDetachShader(program, fragment);
            return program;
        }

        GLint length = 0;
        glGetProgramiv(program, GL_INFO_LOG_LENGTH, &length);
        std::string log(static_cast<std::size_t>(std::max(length, 1)), '\0');
        glGetProgramInfoLog(program, length, nullptr, log.data());
        std::cerr << "[OpenGL] program link failed (" << path << "):\n" << log << '\n';
        glDeleteProgram(program);
        return 0;
    }

    void ensureRenderer()
    {
        if(!gl_ready) throw std::runtime_error("OpenGL context is not initialized");
        RendererState& state = rendererState();
        if(state.default_program) return;

        static const std::string vertex_source = std::string(glsl_version) + R"GLSL(
layout(location = 0) in vec2 a_position;
layout(location = 1) in vec4 a_color;
layout(location = 2) in vec2 a_texcoord;
uniform mat4 u_view;
uniform mat4 u_projection;
uniform mat4 u_model;
uniform vec2 u_texture_size;
out vec2 v_texcoord;
out vec4 v_color;
void main()
{
    v_texcoord = a_texcoord / u_texture_size;
    v_color = a_color;
    gl_Position = u_projection * u_view * u_model * vec4(a_position, 0.0, 1.0);
})GLSL";
        static const std::string fragment_source = std::string(glsl_version) + fragment_precision + R"GLSL(
in vec2 v_texcoord;
in vec4 v_color;
uniform sampler2D u_texture;
uniform bool u_has_texture;
out vec4 FragColor;
void main()
{
    FragColor = v_color * (u_has_texture ? texture(u_texture, v_texcoord) : vec4(1.0));
})GLSL";

        const GLuint vs = compileShader(GL_VERTEX_SHADER, vertex_source, "built-in vertex");
        const GLuint fs = compileShader(GL_FRAGMENT_SHADER, fragment_source, "built-in fragment");
        if(!vs || !fs)
        {
            if(vs) glDeleteShader(vs);
            if(fs) glDeleteShader(fs);
            throw std::runtime_error("Failed compiling built-in renderer shaders");
        }

        state.default_program = linkProgram(vs, fs, "built-in renderer");
        glDeleteShader(vs);
        glDeleteShader(fs);
        if(!state.default_program)
            throw std::runtime_error("Failed linking built-in renderer program");

        glGenVertexArrays(1, &state.vao);
        glGenBuffers(1, &state.vbo);
        glBindVertexArray(state.vao);
        glBindBuffer(GL_ARRAY_BUFFER, state.vbo);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                              reinterpret_cast<void*>(offsetof(Vertex, position)));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(Vertex),
                              reinterpret_cast<void*>(offsetof(Vertex, color)));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                              reinterpret_cast<void*>(offsetof(Vertex, texCoords)));
        glBindVertexArray(0);
    }

    GLenum primitiveMode(PrimitiveType type)
    {
        switch(type)
        {
            case PrimitiveType::Triangles: return GL_TRIANGLES;
            case PrimitiveType::TriangleStrip: return GL_TRIANGLE_STRIP;
            case PrimitiveType::LineStrip: return GL_LINE_STRIP;
        }
        return GL_TRIANGLES;
    }

    void setBlendMode(const BlendMode& mode)
    {
        glEnable(GL_BLEND);
        if(mode.kind == BlendMode::Kind::Alpha)
        {
            glBlendEquation(GL_FUNC_ADD);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            return;
        }
        if(mode.kind == BlendMode::Kind::Add)
        {
            glBlendEquation(GL_FUNC_ADD);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE);
            return;
        }
        if(mode.kind == BlendMode::Kind::Multiply)
        {
            glBlendEquationSeparate(GL_FUNC_ADD, GL_MIN);
            glBlendFuncSeparate(GL_DST_COLOR, GL_ZERO, GL_ONE, GL_ONE);
            return;
        }
        glBlendEquationSeparate(
            mode.color_equation == BlendMode::Equation::Min ? GL_MIN : GL_FUNC_ADD,
            mode.alpha_equation == BlendMode::Equation::Min ? GL_MIN : GL_FUNC_ADD);
        const auto factor = [](BlendMode::Factor value) {
            return value == BlendMode::Factor::One ? GL_ONE : GL_ZERO;
        };
        glBlendFuncSeparate(factor(mode.color_src), factor(mode.color_dst),
                            factor(mode.alpha_src), factor(mode.alpha_dst));
    }

    Vector2f projectToPixels(const RenderContext& target, Vector2f point)
    {
        glm::vec4 clip = target.projection * target.view * glm::vec4(point.x, point.y, 0.0f, 1.0f);
        if(std::abs(clip.w) > 1e-6f) clip /= clip.w;
        const Vector2u size = target.getViewportSize();
        const Vector2i offset = target.getViewportPosition();
        return {offset.x + (clip.x + 1.0f) * size.x * 0.5f,
                offset.y + (1.0f - clip.y) * size.y * 0.5f};
    }

    std::vector<Vertex> rectangleVertices(Vector2f position, Vector2f size, Color color,
                                          IntRect uv = {{0, 0}, {1, 1}})
    {
        const float u0 = static_cast<float>(uv.position.x);
        const float v0 = static_cast<float>(uv.position.y);
        const float u1 = static_cast<float>(uv.position.x + uv.size.x);
        const float v1 = static_cast<float>(uv.position.y + uv.size.y);
        const Vector2f p0 = position;
        const Vector2f p1 = position + Vector2f{size.x, 0.0f};
        const Vector2f p2 = position + size;
        const Vector2f p3 = position + Vector2f{0.0f, size.y};
        return {
            {p0, color, {u0, v0}}, {p1, color, {u1, v0}}, {p2, color, {u1, v1}},
            {p0, color, {u0, v0}}, {p2, color, {u1, v1}}, {p3, color, {u0, v1}}
        };
    }

    std::string readTextFile(const std::string& path)
    {
        std::ifstream file(path, std::ios::binary);
        if(!file) return {};
        return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    }

    SDL_Joystick* joystickAt(unsigned int index)
    {
        if(index >= joystick_devices.size()) return nullptr;
        SDL_Joystick* joystick = joystick_devices[index];
        return joystick && SDL_JoystickGetAttached(joystick) ? joystick : nullptr;
    }
}

Keyboard::Key Keyboard::mapScancode(SDL_Scancode code)
{
    switch(code)
    {
        case SDL_SCANCODE_A: return Key::A;
        case SDL_SCANCODE_BACKSPACE: return Key::Backspace;
        case SDL_SCANCODE_D: return Key::D;
        case SDL_SCANCODE_DELETE: return Key::Delete;
        case SDL_SCANCODE_E: return Key::E;
        case SDL_SCANCODE_ESCAPE: return Key::Escape;
        case SDL_SCANCODE_F1: return Key::F1;
        case SDL_SCANCODE_F2: return Key::F2;
        case SDL_SCANCODE_F3: return Key::F3;
        case SDL_SCANCODE_F4: return Key::F4;
        case SDL_SCANCODE_F5: return Key::F5;
        case SDL_SCANCODE_F9: return Key::F9;
        case SDL_SCANCODE_F11: return Key::F11;
        case SDL_SCANCODE_GRAVE: return Key::Grave;
        case SDL_SCANCODE_LCTRL: return Key::LControl;
        case SDL_SCANCODE_LEFT: return Key::Left;
        case SDL_SCANCODE_LSHIFT: return Key::LShift;
        case SDL_SCANCODE_1: return Key::Num1;
        case SDL_SCANCODE_2: return Key::Num2;
        case SDL_SCANCODE_3: return Key::Num3;
        case SDL_SCANCODE_4: return Key::Num4;
        case SDL_SCANCODE_5: return Key::Num5;
        case SDL_SCANCODE_6: return Key::Num6;
        case SDL_SCANCODE_7: return Key::Num7;
        case SDL_SCANCODE_8: return Key::Num8;
        case SDL_SCANCODE_9: return Key::Num9;
        case SDL_SCANCODE_Q: return Key::Q;
        case SDL_SCANCODE_RCTRL: return Key::RControl;
        case SDL_SCANCODE_RIGHT: return Key::Right;
        case SDL_SCANCODE_S: return Key::S;
        case SDL_SCANCODE_SPACE: return Key::Space;
        case SDL_SCANCODE_T: return Key::T;
        case SDL_SCANCODE_W: return Key::W;
        default: return Key::Unknown;
    }
}

bool Keyboard::isKeyPressed(Key key)
{
    const Uint8* state = SDL_GetKeyboardState(nullptr);
    if(!state) return false;
    SDL_Scancode code = SDL_SCANCODE_UNKNOWN;
    switch(key)
    {
        case Key::A: code = SDL_SCANCODE_A; break;
        case Key::Backspace: code = SDL_SCANCODE_BACKSPACE; break;
        case Key::D: code = SDL_SCANCODE_D; break;
        case Key::Delete: code = SDL_SCANCODE_DELETE; break;
        case Key::E: code = SDL_SCANCODE_E; break;
        case Key::Escape: code = SDL_SCANCODE_ESCAPE; break;
        case Key::F1: code = SDL_SCANCODE_F1; break;
        case Key::F2: code = SDL_SCANCODE_F2; break;
        case Key::F3: code = SDL_SCANCODE_F3; break;
        case Key::F4: code = SDL_SCANCODE_F4; break;
        case Key::F5: code = SDL_SCANCODE_F5; break;
        case Key::F9: code = SDL_SCANCODE_F9; break;
        case Key::F11: code = SDL_SCANCODE_F11; break;
        case Key::Grave: code = SDL_SCANCODE_GRAVE; break;
        case Key::LControl: code = SDL_SCANCODE_LCTRL; break;
        case Key::Left: code = SDL_SCANCODE_LEFT; break;
        case Key::LShift: code = SDL_SCANCODE_LSHIFT; break;
        case Key::Num1: code = SDL_SCANCODE_1; break;
        case Key::Num2: code = SDL_SCANCODE_2; break;
        case Key::Num3: code = SDL_SCANCODE_3; break;
        case Key::Num4: code = SDL_SCANCODE_4; break;
        case Key::Num5: code = SDL_SCANCODE_5; break;
        case Key::Num6: code = SDL_SCANCODE_6; break;
        case Key::Num7: code = SDL_SCANCODE_7; break;
        case Key::Num8: code = SDL_SCANCODE_8; break;
        case Key::Num9: code = SDL_SCANCODE_9; break;
        case Key::Q: code = SDL_SCANCODE_Q; break;
        case Key::RControl: code = SDL_SCANCODE_RCTRL; break;
        case Key::Right: code = SDL_SCANCODE_RIGHT; break;
        case Key::S: code = SDL_SCANCODE_S; break;
        case Key::Space: code = SDL_SCANCODE_SPACE; break;
        case Key::T: code = SDL_SCANCODE_T; break;
        case Key::W: code = SDL_SCANCODE_W; break;
        case Key::Unknown: return false;
    }
    return state[code] != 0;
}

Vector2i Mouse::getPosition(const RenderWindow& window)
{
    (void)window;
    int x = 0, y = 0;
    SDL_GetMouseState(&x, &y);
    return {x, y};
}

Clock::Clock() : started(std::chrono::steady_clock::now()) {}
Clock::Time Clock::restart()
{
    const auto now = std::chrono::steady_clock::now();
    const auto elapsed = stopped ? stopped_duration : now - started;
    stopped = false;
    stopped_duration = {};
    started = now;
    return {std::chrono::duration<float>(elapsed).count()};
}
Clock::Time Clock::getElapsedTime() const
{
    const auto elapsed = stopped ? stopped_duration : std::chrono::steady_clock::now() - started;
    return {std::chrono::duration<float>(elapsed).count()};
}
void Clock::stop()
{
    if(stopped) return;
    stopped_duration = std::chrono::steady_clock::now() - started;
    stopped = true;
}

VertexArray::VertexArray(PrimitiveType type, std::size_t count)
    : primitive(type), vertices(count) {}
VertexArray::~VertexArray() { release(); }
VertexArray::VertexArray(const VertexArray& other) : primitive(other.primitive), vertices(other.vertices) {}
VertexArray& VertexArray::operator=(const VertexArray& other)
{
    if(this == &other) return *this;
    release();
    primitive = other.primitive;
    vertices = other.vertices;
    dirty = true;
    return *this;
}
VertexArray::VertexArray(VertexArray&& other) noexcept
    : primitive(other.primitive), vertices(std::move(other.vertices)),
      vao(std::exchange(other.vao, 0)), vbo(std::exchange(other.vbo, 0)), dirty(other.dirty) {}
VertexArray& VertexArray::operator=(VertexArray&& other) noexcept
{
    if(this == &other) return *this;
    release();
    primitive = other.primitive;
    vertices = std::move(other.vertices);
    vao = std::exchange(other.vao, 0);
    vbo = std::exchange(other.vbo, 0);
    dirty = other.dirty;
    return *this;
}
void VertexArray::release()
{
    if(gl_ready)
    {
        if(vbo) glDeleteBuffers(1, &vbo);
        if(vao) glDeleteVertexArrays(1, &vao);
    }
    vao = vbo = 0;
}
void VertexArray::upload()
{
    ensureRenderer();
    if(!vao)
    {
        glGenVertexArrays(1, &vao);
        glGenBuffers(1, &vbo);
        glBindVertexArray(vao);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                              reinterpret_cast<void*>(offsetof(Vertex, position)));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(Vertex),
                              reinterpret_cast<void*>(offsetof(Vertex, color)));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                              reinterpret_cast<void*>(offsetof(Vertex, texCoords)));
        dirty = true;
    }
    if(dirty)
    {
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices.size() * sizeof(Vertex)),
                     vertices.data(), GL_STATIC_DRAW);
        dirty = false;
    }
}
void VertexArray::clear() { vertices.clear(); dirty = true; }
void VertexArray::append(const Vertex& vertex) { vertices.push_back(vertex); dirty = true; }

struct Texture::Data
{
    GLuint id = 0;
    Vector2u size{};
    bool repeated = false;
    bool smooth = false;
    bool render_target = false;
bool owns_id = true;
    std::vector<uint8_t> pixels;
    ~Data()
    {
    if(owns_id && id && gl_ready) glDeleteTextures(1, &id);
    }
};

Texture::Texture() : data(std::make_shared<Data>()) {}
Texture::Texture(Vector2u size) : Texture()
{
    data->size = size;
    data->pixels.resize(static_cast<std::size_t>(size.x) * size.y * 4);
    ensureRenderer();
    glGenTextures(1, &data->id);
    glBindTexture(GL_TEXTURE_2D, data->id);
    GLint previous_unpack_buffer = 0;
    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &previous_unpack_buffer);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, static_cast<GLsizei>(size.x),
                 static_cast<GLsizei>(size.y), 0, GL_RGBA, GL_UNSIGNED_BYTE,
                 data->pixels.data());
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, static_cast<GLuint>(previous_unpack_buffer));
    setSmooth(false);
    setRepeated(false);
}
Texture::Texture(const Texture& texture) : data(texture.data) {}
bool Texture::loadFromFile(const std::string& path)
{
    Image image;
    if(!image.loadFromFile(path)) return false;
    return loadFromImage(image);
}
bool Texture::loadFromImage(const Image& image)
{
    if(image.size.x == 0 || image.size.y == 0) return false;
    if(data.use_count() != 1) data = std::make_shared<Data>();
#ifdef HEADLESS_BUILD
    // Dedicated servers load pack textures to preserve content metadata and
    // dimensions, but never render them. Keep decoded pixels in CPU memory
    // without requiring a window or an OpenGL context.
    data->size = image.size;
    data->render_target = false;
    data->pixels = image.pixels;
    data->id = 0;
    return true;
#else
    ensureRenderer();
    if(data->id) glDeleteTextures(1, &data->id);
    data->size = image.size;
    data->render_target = false;
    data->pixels = image.pixels;
    glGenTextures(1, &data->id);
    glBindTexture(GL_TEXTURE_2D, data->id);
    GLint previous_unpack_buffer = 0;
    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &previous_unpack_buffer);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, static_cast<GLsizei>(data->size.x),
                 static_cast<GLsizei>(data->size.y), 0, GL_RGBA, GL_UNSIGNED_BYTE,
                 data->pixels.data());
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, static_cast<GLuint>(previous_unpack_buffer));
    setSmooth(data->smooth);
    setRepeated(data->repeated);
    return true;
#endif
}
bool Image::copy(const Image& source, Vector2u destination, IntRect source_rect)
{
    if(source_rect.position.x < 0 || source_rect.position.y < 0 ||
       source_rect.size.x < 0 || source_rect.size.y < 0 ||
       static_cast<unsigned int>(source_rect.position.x + source_rect.size.x) > source.size.x ||
       static_cast<unsigned int>(source_rect.position.y + source_rect.size.y) > source.size.y ||
       destination.x > size.x || destination.y > size.y ||
       static_cast<unsigned int>(source_rect.size.x) > size.x - destination.x ||
       static_cast<unsigned int>(source_rect.size.y) > size.y - destination.y)
        return false;
    const std::size_t row_bytes = static_cast<std::size_t>(source_rect.size.x) * 4;
    std::vector<uint8_t> copied;
    const uint8_t* source_pixels = source.pixels.data();
    if(this == &source)
    {
        copied = source.pixels;
        source_pixels = copied.data();
    }
    for(int row = 0; row < source_rect.size.y; ++row)
    {
        const std::size_t source_offset =
            (static_cast<std::size_t>(source_rect.position.y + row) * source.size.x +
             static_cast<std::size_t>(source_rect.position.x)) * 4;
        const std::size_t destination_offset =
            (static_cast<std::size_t>(destination.y + static_cast<unsigned int>(row)) * size.x +
             destination.x) * 4;
        std::memcpy(pixels.data() + destination_offset, source_pixels + source_offset, row_bytes);
    }
    return true;
}
void Texture::update(const uint8_t* pixels)
{
    if(!data || !data->id) return;
    ensureRenderer();
    const std::size_t size = static_cast<std::size_t>(data->size.x) * data->size.y * 4;
    data->pixels.assign(pixels, pixels + size);
    glBindTexture(GL_TEXTURE_2D, data->id);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, static_cast<GLsizei>(data->size.x),
                    static_cast<GLsizei>(data->size.y), GL_RGBA, GL_UNSIGNED_BYTE, pixels);
}
void Texture::update(const uint8_t* pixels, Vector2u size, Vector2u destination)
{
    if(!data || !data->id) return;
    ensureRenderer();
    glBindTexture(GL_TEXTURE_2D, data->id);
    glTexSubImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(destination.x),
                    static_cast<GLint>(destination.y), static_cast<GLsizei>(size.x),
                    static_cast<GLsizei>(size.y), GL_RGBA, GL_UNSIGNED_BYTE, pixels);
}
void Texture::update(const RenderWindow& window)
{
    const Vector2u size = window.getSize();
    if(!data || !data->id || size.x != data->size.x || size.y != data->size.y)
        throw std::invalid_argument("Screenshot texture size must match the render window");
    ensureRenderer();
    std::vector<uint8_t> pixels(static_cast<std::size_t>(size.x) * size.y * 4);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glReadBuffer(GL_BACK);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, static_cast<GLsizei>(size.x), static_cast<GLsizei>(size.y),
                 GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    const std::size_t row_size = static_cast<std::size_t>(size.x) * 4;
    for(unsigned int y = 0; y < size.y / 2; ++y)
    {
        auto top = pixels.begin() + static_cast<std::ptrdiff_t>(y) * row_size;
        auto bottom = pixels.begin() + static_cast<std::ptrdiff_t>(size.y - y - 1) * row_size;
        std::swap_ranges(top, top + static_cast<std::ptrdiff_t>(row_size), bottom);
    }
    data->pixels = pixels;
    glBindTexture(GL_TEXTURE_2D, data->id);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, static_cast<GLsizei>(size.x),
                    static_cast<GLsizei>(size.y), GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
}
void Texture::setRepeated(bool repeated)
{
    if(!data) return;
    data->repeated = repeated;
    if(data->id)
    {
        glBindTexture(GL_TEXTURE_2D, data->id);
        const GLint wrap = repeated ? GL_REPEAT : GL_CLAMP_TO_EDGE;
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
    }
}
void Texture::setSmooth(bool smooth)
{
    if(!data) return;
    data->smooth = smooth;
    if(data->id)
    {
        glBindTexture(GL_TEXTURE_2D, data->id);
        const GLint filter = smooth ? GL_LINEAR : GL_NEAREST;
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    }
}
Vector2u Texture::getSize() const { return data ? data->size : Vector2u{}; }
GLuint Texture::getNativeHandle() const { return data ? data->id : 0; }
Image Texture::copyToImage() const
{
    Image result;
    if(!data) return result;
    result.size = data->size;
    result.pixels = data->pixels;
    return result;
}

Image::Image(Vector2u size, Color color) : size(size),
    pixels(static_cast<std::size_t>(size.x) * size.y * 4)
{
    for(std::size_t i = 0; i < pixels.size(); i += 4)
    {
        pixels[i] = color.r; pixels[i + 1] = color.g;
        pixels[i + 2] = color.b; pixels[i + 3] = color.a;
    }
}
Image::Image(Vector2u size, const uint8_t* source_pixels) : size(size),
    pixels(static_cast<std::size_t>(size.x) * size.y * 4)
{
    if(source_pixels) std::copy(source_pixels, source_pixels + pixels.size(), pixels.begin());
}
bool Image::loadFromFile(const std::string& path)
{
    int width = 0, height = 0, channels = 0;
    stbi_uc* decoded = stbi_load(path.c_str(), &width, &height, &channels, STBI_rgb_alpha);
    if(!decoded)
    {
        std::cerr << "[stb_image] failed to load " << path << ": " << stbi_failure_reason() << '\n';
        return false;
    }
    size = {static_cast<unsigned int>(width), static_cast<unsigned int>(height)};
    pixels.assign(decoded, decoded + static_cast<std::size_t>(width) * height * 4);
    stbi_image_free(decoded);
    return true;
}
bool Image::saveToFile(const std::filesystem::path& path) const
{
    if(size.x == 0 || size.y == 0 || pixels.empty()) return false;
    png_image output{};
    output.version = PNG_IMAGE_VERSION;
    output.width = size.x;
    output.height = size.y;
    output.format = PNG_FORMAT_RGBA;
    if(!png_image_write_to_file(&output, path.string().c_str(), 0, pixels.data(), 0, nullptr))
    {
        std::cerr << "[libpng] failed to write " << path << ": " << output.message << '\n';
        return false;
    }
    return true;
}
Color Image::getPixel(Vector2u pixel) const
{
    if(pixel.x >= size.x || pixel.y >= size.y) return Color::Transparent;
    const std::size_t index = (static_cast<std::size_t>(pixel.y) * size.x + pixel.x) * 4;
    return {pixels[index], pixels[index + 1], pixels[index + 2], pixels[index + 3]};
}
void Image::setPixel(Vector2u pixel, Color color)
{
    if(pixel.x >= size.x || pixel.y >= size.y) return;
    const std::size_t index = (static_cast<std::size_t>(pixel.y) * size.x + pixel.x) * 4;
    pixels[index] = color.r; pixels[index + 1] = color.g;
    pixels[index + 2] = color.b; pixels[index + 3] = color.a;
}

Shader::~Shader() { if(program_id && gl_ready) glDeleteProgram(program_id); }
Shader::Shader(Shader&& other) noexcept : program_id(std::exchange(other.program_id, 0)) {}
Shader& Shader::operator=(Shader&& other) noexcept
{
    if(this == &other) return *this;
    if(program_id && gl_ready) glDeleteProgram(program_id);
    program_id = std::exchange(other.program_id, 0);
    return *this;
}
bool Shader::loadFromFile(const std::string& path, Type)
{
    ensureRenderer();
    std::string fragment = readTextFile(path);
    if(fragment.empty())
    {
        std::cerr << "[OpenGL] unable to read shader: " << path << '\n';
        return false;
    }
    auto replaceAll = [&](const std::string& from, const std::string& to)
    {
        std::size_t pos = 0;
        while((pos = fragment.find(from, pos)) != std::string::npos)
        {
            fragment.replace(pos, from.size(), to);
            pos += to.size();
        }
    };
    replaceAll("uniform sampler2D texture;", "uniform sampler2D u_texture;");
    replaceAll("gl_TexCoord[0].xy", "v_texcoord");
    replaceAll("gl_Color", "v_color");
    replaceAll("texture2D(", "texture(");
    replaceAll("texture(texture,", "texture(u_texture,");
    replaceAll("gl_FragColor", "FragColor");
    fragment = std::string(glsl_version) + fragment_precision + "in vec2 v_texcoord;\nin vec4 v_color;\nout vec4 FragColor;\n" + fragment;
    const std::string vertex = std::string(glsl_version) + R"GLSL(
layout(location = 0) in vec2 a_position;
layout(location = 1) in vec4 a_color;
layout(location = 2) in vec2 a_texcoord;
uniform mat4 u_view;
uniform mat4 u_projection;
uniform mat4 u_model;
uniform vec2 u_texture_size;
out vec2 v_texcoord;
out vec4 v_color;
void main() {
  v_texcoord = a_texcoord / u_texture_size;
  v_color = a_color;
  gl_Position = u_projection * u_view * u_model * vec4(a_position, 0.0, 1.0);
})GLSL";
    GLuint vs = compileShader(GL_VERTEX_SHADER, vertex, path + " vertex");
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, fragment, path);
    if(!vs || !fs)
    {
        if(vs) glDeleteShader(vs);
        if(fs) glDeleteShader(fs);
        return false;
    }
    GLuint next = linkProgram(vs, fs, path);
    glDeleteShader(vs);
    glDeleteShader(fs);
    if(!next) return false;
    if(program_id) glDeleteProgram(program_id);
    program_id = next;
    return true;
}
void Shader::setUniform(const std::string& name, float value)
{
    if(!program_id) return;
    glUseProgram(program_id);
    GLint location = glGetUniformLocation(program_id, name.c_str());
    if(location >= 0) glUniform1f(location, value);
}
void Shader::setUniform(const std::string& name, int value)
{
    if(!program_id) return;
    glUseProgram(program_id);
    GLint location = glGetUniformLocation(program_id, name.c_str());
    if(location >= 0) glUniform1i(location, value);
}
void Shader::setUniform(const std::string& name, Glsl::Vec2 value)
{
    if(!program_id) return;
    glUseProgram(program_id);
    GLint location = glGetUniformLocation(program_id, name.c_str());
    if(location >= 0) glUniform2f(location, value.x, value.y);
}
void Shader::setUniform(const std::string& name, Glsl::Vec4 value)
{
    if(!program_id) return;
    glUseProgram(program_id);
    GLint location = glGetUniformLocation(program_id, name.c_str());
    if(location >= 0) glUniform4f(location, value.x, value.y, value.z, value.w);
}

VideoMode VideoMode::getDesktopMode()
{
    initializeSDL();
    SDL_DisplayMode mode{};
    if(SDL_GetDesktopDisplayMode(0, &mode) != 0)
        throw std::runtime_error(std::string("SDL_GetDesktopDisplayMode: ") + SDL_GetError());
    return VideoMode({static_cast<unsigned int>(mode.w), static_cast<unsigned int>(mode.h)});
}
View::View(FloatRect rect) : center(rect.position + rect.size * 0.5f), size(rect.size) {}
View::View(Vector2f center_value, Vector2f size_value) : center(center_value), size(size_value) {}
void Transform::translate(Vector2f value)
{
    this->value = glm::translate(this->value, glm::vec3(value.x, value.y, 0.0f));
}
void Transform::scale(Vector2f value)
{
    this->value = glm::scale(this->value, glm::vec3(value.x, value.y, 1.0f));
}
Vector2f Transform::transformPoint(Vector2f point) const
{
    const glm::vec4 result = value * glm::vec4(point.x, point.y, 0.0f, 1.0f);
    return {result.x, result.y};
}

Sprite::Sprite(const Texture& value) : texture(&value) {}
void Sprite::setSize(Vector2f value)
{
    const Vector2f original = getLocalBounds().size;
    if(original.x > 0.0f && original.y > 0.0f)
        scale = {value.x / original.x, value.y / original.y};
}
FloatRect Sprite::getLocalBounds() const
{
    const Vector2u texture_size = texture ? texture->getSize() : Vector2u{};
    const Vector2f size = texture_rect
        ? Vector2f{static_cast<float>(texture_rect->size.x), static_cast<float>(texture_rect->size.y)}
        : Vector2f{static_cast<float>(texture_size.x), static_cast<float>(texture_size.y)};
    return {{0.0f, 0.0f}, size};
}
IntRect Sprite::getTextureRect() const
{
    if(texture_rect) return *texture_rect;
    const Vector2u texture_size = texture ? texture->getSize() : Vector2u{};
    return {{0, 0}, {static_cast<int>(texture_size.x), static_cast<int>(texture_size.y)}};
}
FloatRect Sprite::getGlobalBounds() const
{
    FloatRect bounds = getLocalBounds();
    return {position - origin, {bounds.size.x * scale.x, bounds.size.y * scale.y}};
}
RectangleShape::RectangleShape(Vector2f dimensions) : size(dimensions) {}
FloatRect RectangleShape::getGlobalBounds() const
{
    return {position - origin, {size.x * scale.x, size.y * scale.y}};
}
CircleShape::CircleShape(float value, unsigned int count) : radius(value), point_count(count) {}
bool Font::openFromFile(const std::string& path)
{
#ifdef HEADLESS_BUILD
    (void)path;
    return false;
#else
    if(!ImGui::GetCurrentContext()) return false;
    font = ImGui::GetIO().Fonts->AddFontFromFileTTF(path.c_str(), 16.0f);
    if(font) ImGui_ImplOpenGL3_CreateFontsTexture();
    return font != nullptr;
#endif
}
Text::Text(const Font& font_value, std::string value, unsigned int character_size)
    : font(&font_value), value(std::move(value)), character_size(character_size) {}
FloatRect Text::getLocalBounds() const
{
#ifndef HEADLESS_BUILD
    if(font && font->nativeFont())
    {
        const ImVec2 size = font->nativeFont()->CalcTextSizeA(
            static_cast<float>(character_size), FLT_MAX, 0.0f,
            value.data(), value.data() + value.size());
        return {{0.0f, 0.0f}, {size.x, size.y}};
    }
#endif
    return {{0.0f, 0.0f}, {static_cast<float>(value.size() * character_size) * 0.6f,
                            static_cast<float>(character_size)}};
}
float Text::getCharacterPosition(std::size_t index) const
{
    const std::size_t count = std::min(index, value.size());
#ifndef HEADLESS_BUILD
    if(font && font->nativeFont())
        return font->nativeFont()->CalcTextSizeA(
            static_cast<float>(character_size), FLT_MAX, 0.0f,
            value.data(), value.data() + count).x * scale.x;
#endif
    return static_cast<float>(count * character_size) * 0.6f * scale.x;
}
FloatRect Text::getGlobalBounds() const
{
    FloatRect bounds = getLocalBounds();
    return {{position.x - origin.x * scale.x + bounds.position.x * scale.x,
             position.y - origin.y * scale.y + bounds.position.y * scale.y},
            {bounds.size.x * scale.x, bounds.size.y * scale.y}};
}

void RenderContext::bind() const
{
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glViewport(viewport_offset.x,
               static_cast<GLint>(viewport.y) - viewport_offset.y -
                   static_cast<GLint>(active_viewport.y),
               static_cast<GLsizei>(active_viewport.x),
               static_cast<GLsizei>(active_viewport.y));
}
void RenderContext::clear(Color color)
{
    bind();
    glClearColor(color.r / 255.0f, color.g / 255.0f, color.b / 255.0f, color.a / 255.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
}
void RenderContext::setView(const View& next)
{
    current_view = next;
    const FloatRect area = current_view.getViewport();
    viewport_offset = {static_cast<int>(area.position.x * viewport.x),
                       static_cast<int>(area.position.y * viewport.y)};
    active_viewport = {static_cast<unsigned int>(area.size.x * viewport.x),
                       static_cast<unsigned int>(area.size.y * viewport.y)};
    updateMatrices();
}
void RenderContext::updateMatrices()
{
    const float width = std::copysign(std::max(std::abs(current_view.size.x), 1.0f),
                                      current_view.size.x);
    const float height = std::copysign(std::max(std::abs(current_view.size.y), 1.0f),
                                       current_view.size.y);
    const float left = current_view.center.x - width * 0.5f;
    const float right = current_view.center.x + width * 0.5f;
    const float top = current_view.center.y - height * 0.5f;
    const float bottom = current_view.center.y + height * 0.5f;
    view = glm::mat4(1.0f);
    projection = glm::ortho(left, right, bottom, top, -1.0f, 1.0f);
}

void RenderContext::draw(const VertexArray& vertices, const RenderStates& states)
{
    if(vertices.getVertexCount() == 0) return;
    ensureRenderer();
    bind();
    const GLuint program = states.shader && states.shader->program()
        ? states.shader->program() : rendererState().default_program;
    glUseProgram(program);
    auto uniformMatrix = [&](const char* name, const glm::mat4& matrix)
    {
        const GLint loc = glGetUniformLocation(program, name);
        if(loc >= 0) glUniformMatrix4fv(loc, 1, GL_FALSE, glm::value_ptr(matrix));
    };
    uniformMatrix("u_view", view);
    uniformMatrix("u_projection", projection);
    uniformMatrix("u_model", states.transform.matrix());
    const GLint texture_size_location = glGetUniformLocation(program, "u_texture_size");
    if(texture_size_location >= 0)
    {
        const Vector2u size = states.texture ? states.texture->getSize() : Vector2u{1, 1};
        glUniform2f(texture_size_location, static_cast<float>(std::max(size.x, 1u)),
                    static_cast<float>(std::max(size.y, 1u)));
    }
    if(states.texture && states.texture->getNativeHandle())
    {
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, states.texture->getNativeHandle());
        GLint loc = glGetUniformLocation(program, "u_texture");
        if(loc >= 0) glUniform1i(loc, 0);
        loc = glGetUniformLocation(program, "u_has_texture");
        if(loc >= 0) glUniform1i(loc, GL_TRUE);
    }
    else
    {
        GLint loc = glGetUniformLocation(program, "u_has_texture");
        if(loc >= 0) glUniform1i(loc, GL_FALSE);
    }
    setBlendMode(states.blendMode);
    const_cast<VertexArray&>(vertices).upload();
    glBindVertexArray(vertices.vao);
    glDrawArrays(primitiveMode(vertices.primitive), 0, static_cast<GLsizei>(vertices.getVertexCount()));
    glBindVertexArray(0);
}
void RenderContext::draw(const Sprite& sprite, const Shader* shader)
{
    if(!sprite.texture) return;
    const FloatRect rect = sprite.getLocalBounds();
    const Vector2f position = sprite.position - sprite.origin;
    IntRect uv = sprite.texture_rect.value_or(IntRect{{0, 0}, {
        static_cast<int>(sprite.texture->getSize().x), static_cast<int>(sprite.texture->getSize().y)}});
    if(sprite.texture->data && sprite.texture->data->render_target)
    {
        uv.position.y += uv.size.y;
        uv.size.y = -uv.size.y;
    }
    VertexArray vertices(PrimitiveType::Triangles);
    for(const Vertex& vertex : rectangleVertices({}, rect.size, sprite.color, uv))
        vertices.append(vertex);
    RenderStates states;
    states.texture = sprite.texture;
    states.shader = const_cast<Shader*>(shader);
    states.transform.translate(position);
    states.transform.scale(sprite.scale);
    draw(vertices, states);
}
void RenderContext::draw(const RectangleShape& shape, const Shader* shader)
{
    VertexArray vertices(PrimitiveType::Triangles);
    IntRect uv = shape.texture_rect.value_or(shape.texture
        ? IntRect{{0, 0}, {static_cast<int>(shape.texture->getSize().x),
                           static_cast<int>(shape.texture->getSize().y)}}
        : IntRect{{0, 0}, {1, 1}});
    if(shape.texture && shape.texture->data && shape.texture->data->render_target)
    {
        uv.position.y += uv.size.y;
        uv.size.y = -uv.size.y;
    }
    for(const Vertex& vertex : rectangleVertices({}, shape.size, shape.fill, uv))
        vertices.append(vertex);
    RenderStates states;
    states.texture = shape.texture;
    states.shader = const_cast<Shader*>(shader);
    states.transform.translate(shape.position - shape.origin);
    states.transform.scale(shape.scale);
    draw(vertices, states);
    if(shape.outline_thickness != 0.0f)
    {
        const float t = shape.outline_thickness;
        const Vector2f p = shape.position - shape.origin;
        VertexArray outline(PrimitiveType::Triangles);
        const std::array<std::pair<Vector2f, Vector2f>, 4> bars{{
            {{-t, -t}, {shape.size.x + 2.0f * t, t}},
            {{-t, shape.size.y}, {shape.size.x + 2.0f * t, t}},
            {{-t, 0.0f}, {t, shape.size.y}},
            {{shape.size.x, 0.0f}, {t, shape.size.y}}
        }};
        for(const auto& [bar_pos, bar_size] : bars)
            for(const auto& vertex : rectangleVertices(bar_pos, bar_size, shape.outline))
                outline.append(vertex);
        RenderStates outline_states;
        outline_states.transform.translate(p);
        outline_states.transform.scale(shape.scale);
        draw(outline, outline_states);
    }
}
void RenderContext::draw(const CircleShape& shape)
{
    if(shape.point_count < 3) return;
    VertexArray vertices(PrimitiveType::Triangles);
    const float rotation = glm::radians(shape.rotation) - glm::half_pi<float>();
    for(unsigned int i = 0; i < shape.point_count; ++i)
    {
        const float a0 = rotation + static_cast<float>(i) * 2.0f * glm::pi<float>() / shape.point_count;
        const float a1 = rotation + static_cast<float>(i + 1) * 2.0f * glm::pi<float>() / shape.point_count;
        const Vector2f center = shape.position - shape.origin + Vector2f{shape.radius, shape.radius};
        const Vector2f p0 = center + Vector2f{std::cos(a0), std::sin(a0)} * shape.radius;
        const Vector2f p1 = center + Vector2f{std::cos(a1), std::sin(a1)} * shape.radius;
        vertices.append({center, shape.fill, {}});
        vertices.append({p0, shape.fill, {}});
        vertices.append({p1, shape.fill, {}});
    }
    draw(vertices);
}
void RenderContext::draw(const Text& text)
{
#ifndef HEADLESS_BUILD
    if(!text_rendering_enabled || !ImGui::GetCurrentContext()) return;
    const Vector2f pixel = projectToPixels(*this, {
        text.position.x - text.origin.x * text.scale.x,
        text.position.y - text.origin.y * text.scale.y});
    const float zoom = viewport.y / std::max(std::abs(current_view.size.y), 1.0f);
    const float font_size = std::max(1.0f, text.character_size * zoom * std::abs(text.scale.y));
    ImFont* font = text.font ? text.font->nativeFont() : nullptr;
    if(!font || font->FontSize <= 0.0f) return;

    ImGuiIO& io = ImGui::GetIO();
    const GLuint atlas_id = static_cast<GLuint>(static_cast<intptr_t>(io.Fonts->TexID));
    if(!atlas_id || io.Fonts->TexWidth <= 0 || io.Fonts->TexHeight <= 0) return;

    const Vector2i viewport_offset = getViewportPosition();
    const float origin_x = pixel.x - static_cast<float>(viewport_offset.x);
    const float origin_y = pixel.y - static_cast<float>(viewport_offset.y);
    const float glyph_scale_x = text.character_size * zoom * std::abs(text.scale.x) / font->FontSize;
    const float glyph_scale_y = text.character_size * zoom * std::abs(text.scale.y) / font->FontSize;

    struct PositionedGlyph
    {
        const ImFontGlyph* glyph;
        float x;
        float y;
    };
    std::vector<PositionedGlyph> glyphs;
    glyphs.reserve(text.value.size());

    const char* cursor = text.value.data();
    const char* end = cursor + text.value.size();
    float line_x = 0.0f;
    float line_y = 0.0f;
    while(cursor < end)
    {
        const unsigned char lead = static_cast<unsigned char>(*cursor++);
        if(lead == '\n')
        {
            line_x = 0.0f;
            line_y += font_size;
            continue;
        }
        if(lead == '\r') continue;

        unsigned int codepoint = lead;
        unsigned int continuation_count = 0;
        if((lead & 0xE0) == 0xC0) { codepoint = lead & 0x1F; continuation_count = 1; }
        else if((lead & 0xF0) == 0xE0) { codepoint = lead & 0x0F; continuation_count = 2; }
        else if((lead & 0xF8) == 0xF0) { codepoint = lead & 0x07; continuation_count = 3; }
        for(unsigned int i = 0; i < continuation_count; ++i)
        {
            if(cursor >= end || (static_cast<unsigned char>(*cursor) & 0xC0) != 0x80)
            {
                codepoint = 0xFFFD;
                break;
            }
            codepoint = (codepoint << 6) | (static_cast<unsigned char>(*cursor++) & 0x3F);
        }

        const ImFontGlyph* glyph = font->FindGlyph(static_cast<ImWchar>(codepoint));
        if(!glyph) continue;
        if(glyph->Visible)
            glyphs.push_back({glyph, line_x, line_y});
        line_x += glyph->AdvanceX * glyph_scale_x;
    }

    if(glyphs.empty()) return;

    const float atlas_width = static_cast<float>(io.Fonts->TexWidth);
    const float atlas_height = static_cast<float>(io.Fonts->TexHeight);
    auto appendGlyph = [&](VertexArray& vertices, const PositionedGlyph& placed,
                           float offset_x, float offset_y, Color color)
    {
        const ImFontGlyph& glyph = *placed.glyph;
        const float left = origin_x + placed.x + glyph.X0 * glyph_scale_x + offset_x;
        const float top = origin_y + placed.y + glyph.Y0 * glyph_scale_y + offset_y;
        const float right = origin_x + placed.x + glyph.X1 * glyph_scale_x + offset_x;
        const float bottom = origin_y + placed.y + glyph.Y1 * glyph_scale_y + offset_y;
        const Vector2f tl{left, top}, tr{right, top}, br{right, bottom}, bl{left, bottom};
        const Vector2f uv_tl{glyph.U0 * atlas_width, glyph.V0 * atlas_height};
        const Vector2f uv_tr{glyph.U1 * atlas_width, glyph.V0 * atlas_height};
        const Vector2f uv_br{glyph.U1 * atlas_width, glyph.V1 * atlas_height};
        const Vector2f uv_bl{glyph.U0 * atlas_width, glyph.V1 * atlas_height};
        vertices.append({tl, color, uv_tl});
        vertices.append({tr, color, uv_tr});
        vertices.append({br, color, uv_br});
        vertices.append({tl, color, uv_tl});
        vertices.append({br, color, uv_br});
        vertices.append({bl, color, uv_bl});
    };

    VertexArray foreground;
    VertexArray outline;
    foreground = VertexArray(PrimitiveType::Triangles);
    if(text.outline_thickness > 0.0f)
    {
        const float thickness = text.outline_thickness * zoom *
                                std::max(std::abs(text.scale.x), std::abs(text.scale.y));
        for(const PositionedGlyph& glyph : glyphs)
        {
            appendGlyph(outline, glyph, -thickness, 0.0f, text.outline_color);
            appendGlyph(outline, glyph, thickness, 0.0f, text.outline_color);
            appendGlyph(outline, glyph, 0.0f, -thickness, text.outline_color);
            appendGlyph(outline, glyph, 0.0f, thickness, text.outline_color);
            appendGlyph(foreground, glyph, 0.0f, 0.0f, text.color);
        }
    }
    else
    {
        for(const PositionedGlyph& glyph : glyphs)
            appendGlyph(foreground, glyph, 0.0f, 0.0f, text.color);
    }

    static Texture atlas_texture;
    atlas_texture.data->id = atlas_id;
    atlas_texture.data->size = {static_cast<unsigned int>(io.Fonts->TexWidth),
                                static_cast<unsigned int>(io.Fonts->TexHeight)};
    atlas_texture.data->owns_id = false;

    RenderStates states;
    states.texture = &atlas_texture;
    const glm::mat4 previous_view = view;
    const glm::mat4 previous_projection = projection;
    const Vector2u viewport_size = getViewportSize();
    view = glm::mat4(1.0f);
    projection = glm::ortho(0.0f, static_cast<float>(viewport_size.x),
                            static_cast<float>(viewport_size.y), 0.0f, -1.0f, 1.0f);
    if(outline.getVertexCount() > 0) draw(outline, states);
    draw(foreground, states);
    view = previous_view;
    projection = previous_projection;
#else
    (void)text;
#endif
}

RenderTexture::RenderTexture(Vector2u size) { create(size); }
RenderTexture::RenderTexture(RenderTexture&& other) noexcept
    : RenderContext(std::move(other)), framebuffer_id(std::exchange(other.framebuffer_id, 0)),
      depth_stencil(std::exchange(other.depth_stencil, 0)), texture(std::move(other.texture)) {}
RenderTexture& RenderTexture::operator=(RenderTexture&& other) noexcept
{
    if(this == &other) return *this;
    if(gl_ready)
    {
        if(depth_stencil) glDeleteRenderbuffers(1, &depth_stencil);
        if(framebuffer_id) glDeleteFramebuffers(1, &framebuffer_id);
    }
    RenderContext::operator=(std::move(other));
    framebuffer_id = std::exchange(other.framebuffer_id, 0);
    depth_stencil = std::exchange(other.depth_stencil, 0);
    texture = std::move(other.texture);
    return *this;
}
bool RenderTexture::create(Vector2u size)
{
    ensureRenderer();
    if(framebuffer_id) glDeleteFramebuffers(1, &framebuffer_id);
    if(depth_stencil) glDeleteRenderbuffers(1, &depth_stencil);
    texture = Texture(size);
    texture.data->render_target = true;
    viewport = size;
    glGenFramebuffers(1, &framebuffer_id);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer_id);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                           texture.getNativeHandle(), 0);
    glGenRenderbuffers(1, &depth_stencil);
    glBindRenderbuffer(GL_RENDERBUFFER, depth_stencil);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8,
                          static_cast<GLsizei>(size.x), static_cast<GLsizei>(size.y));
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT,
                              GL_RENDERBUFFER, depth_stencil);
    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if(status != GL_FRAMEBUFFER_COMPLETE)
        throw std::runtime_error("OpenGL framebuffer is incomplete");
    setView(View(FloatRect({0.0f, 0.0f}, {static_cast<float>(size.x), static_cast<float>(size.y)})));
    framebuffer = framebuffer_id;
    return true;
}
void RenderTexture::clear(Color color) { RenderContext::clear(color); }
void RenderTexture::display() {}
Image RenderTexture::copyToImage() const
{
    ensureRenderer();
    GLint previous_framebuffer = 0;
    GLint previous_read_buffer = GL_BACK;
    GLint previous_pack_buffer = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previous_framebuffer);
    glGetIntegerv(GL_READ_BUFFER, &previous_read_buffer);
    glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &previous_pack_buffer);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, framebuffer_id);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    std::vector<uint8_t> pixels(static_cast<std::size_t>(viewport.x) * viewport.y * 4);
    glReadPixels(0, 0, static_cast<GLsizei>(viewport.x), static_cast<GLsizei>(viewport.y),
                 GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(previous_framebuffer));
    glReadBuffer(static_cast<GLenum>(previous_read_buffer));
    glBindBuffer(GL_PIXEL_PACK_BUFFER, static_cast<GLuint>(previous_pack_buffer));
    const std::size_t row_size = static_cast<std::size_t>(viewport.x) * 4;
    for(unsigned int y = 0; y < viewport.y / 2; ++y)
    {
        auto top = pixels.begin() + static_cast<std::ptrdiff_t>(y) * row_size;
        auto bottom = pixels.begin() + static_cast<std::ptrdiff_t>(viewport.y - y - 1) * row_size;
        std::swap_ranges(top, top + static_cast<std::ptrdiff_t>(row_size), bottom);
    }
    return Image(viewport, pixels.data());
}

RenderWindow::~RenderWindow() { close(); }
void RenderWindow::create(VideoMode mode, const std::string& title, State state)
{
    if(window) close();
    initializeSDL();
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
#ifdef __EMSCRIPTEN__
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
#else
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
#endif
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);

    Uint32 flags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
    if(state == State::Fullscreen) flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
    window = SDL_CreateWindow(title.c_str(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                              static_cast<int>(mode.size.x), static_cast<int>(mode.size.y), flags);
    if(!window) throw std::runtime_error(std::string("SDL_CreateWindow: ") + SDL_GetError());
    gl_context = SDL_GL_CreateContext(window);
    if(!gl_context) throw std::runtime_error(std::string("SDL_GL_CreateContext: ") + SDL_GetError());
    SDL_GL_MakeCurrent(window, gl_context);
#ifndef __EMSCRIPTEN__
    if(!gladLoadGL(reinterpret_cast<GLADloadfunc>(SDL_GL_GetProcAddress)))
        throw std::runtime_error("Failed loading OpenGL 3.3 entry points");
#endif
    gl_ready = true;
    SDL_GL_SetSwapInterval(1);
    int width = 0, height = 0;
    SDL_GL_GetDrawableSize(window, &width, &height);
    viewport = {static_cast<unsigned int>(width), static_cast<unsigned int>(height)};
    setView(getDefaultView());
    ensureRenderer();
}
void RenderWindow::close()
{
    if(gl_context)
    {
        SDL_GL_MakeCurrent(window, gl_context);
        RendererState& state = rendererState();
        if(state.vbo) glDeleteBuffers(1, &state.vbo);
        if(state.vao) glDeleteVertexArrays(1, &state.vao);
        if(state.default_program) glDeleteProgram(state.default_program);
        state = {};
        gl_ready = false;
        if(SDL_GL_GetCurrentContext() == gl_context) SDL_GL_MakeCurrent(window, nullptr);
        SDL_GL_DeleteContext(gl_context);
        gl_context = nullptr;
    }
    if(window)
    {
        SDL_DestroyWindow(window);
        window = nullptr;
    }
}
void RenderWindow::setMode(VideoMode mode, State state)
{
    if(!window) throw std::runtime_error("Cannot change mode of a closed SDL window");
    const Uint32 flags = state == State::Fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0;
    if(SDL_SetWindowFullscreen(window, flags) != 0)
        throw std::runtime_error(std::string("SDL_SetWindowFullscreen: ") + SDL_GetError());
    if(state == State::Windowed)
    {
        SDL_SetWindowSize(window, static_cast<int>(mode.size.x), static_cast<int>(mode.size.y));
        SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    }
    int width = 0, height = 0;
    SDL_GL_GetDrawableSize(window, &width, &height);
    viewport = {static_cast<unsigned int>(width), static_cast<unsigned int>(height)};
    setView(getView());
}
std::optional<Event> RenderWindow::pollEvent()
{
    SDL_Event event{};
    if(!SDL_PollEvent(&event)) return std::nullopt;
    Event result;
    result.native = event;
    switch(event.type)
    {
        case SDL_QUIT: result.value = Event::Closed{}; break;
        case SDL_WINDOWEVENT:
            if(event.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) result.value = Event::FocusGained{};
            else if(event.window.event == SDL_WINDOWEVENT_FOCUS_LOST) result.value = Event::FocusLost{};
            else if(event.window.event == SDL_WINDOWEVENT_ENTER) result.value = Event::MouseEntered{};
            else if(event.window.event == SDL_WINDOWEVENT_LEAVE) result.value = Event::MouseLeft{};
            else if(event.window.event == SDL_WINDOWEVENT_SIZE_CHANGED ||
                    event.window.event == SDL_WINDOWEVENT_RESIZED)
            {
                int w = 0, h = 0;
                SDL_GL_GetDrawableSize(window, &w, &h);
                viewport = {static_cast<unsigned int>(w), static_cast<unsigned int>(h)};
                setView(getView());
                result.value = Event::Resized{viewport};
            }
            break;
        case SDL_KEYDOWN:
        {
            const Keyboard::Key mapped = Keyboard::mapScancode(event.key.keysym.scancode);
            if(!event.key.repeat || mapped == Keyboard::Key::Backspace
               || mapped == Keyboard::Key::Delete || mapped == Keyboard::Key::Left
               || mapped == Keyboard::Key::Right)
            {
                result.value = Event::KeyPressed{mapped};
            }
            break;
        }
        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEBUTTONUP:
        {
            const auto button = event.button.button == SDL_BUTTON_LEFT ? Mouse::Button::Left :
                                event.button.button == SDL_BUTTON_RIGHT ? Mouse::Button::Right :
                                event.button.button == SDL_BUTTON_MIDDLE ? Mouse::Button::Middle :
                                event.button.button == SDL_BUTTON_X1 ? Mouse::Button::X1 : Mouse::Button::X2;
            const Vector2i pos{event.button.x, event.button.y};
            if(event.type == SDL_MOUSEBUTTONDOWN) result.value = Event::MouseButtonPressed{button, pos};
            else result.value = Event::MouseButtonReleased{button, pos};
            break;
        }
        case SDL_MOUSEMOTION:
            result.value = Event::MouseMoved{{event.motion.x, event.motion.y}};
            break;
        case SDL_MOUSEWHEEL:
        {
            const float direction = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1.0f : 1.0f;
            result.value = Event::MouseWheelScrolled{
                direction * static_cast<float>(event.wheel.y),
                {event.wheel.mouseX, event.wheel.mouseY}};
            break;
        }
        case SDL_TEXTINPUT:
        {
            const auto* bytes = reinterpret_cast<const unsigned char*>(event.text.text);
            char32_t cp = bytes[0];
            if((bytes[0] & 0xE0) == 0xC0) cp = ((bytes[0] & 0x1F) << 6) | (bytes[1] & 0x3F);
            else if((bytes[0] & 0xF0) == 0xE0) cp = ((bytes[0] & 0x0F) << 12) |
                                                    ((bytes[1] & 0x3F) << 6) | (bytes[2] & 0x3F);
            else if((bytes[0] & 0xF8) == 0xF0) cp = ((bytes[0] & 7) << 18) |
                ((bytes[1] & 0x3F) << 12) | ((bytes[2] & 0x3F) << 6) | (bytes[3] & 0x3F);
            result.value = Event::TextEntered{cp};
            break;
        }
        case SDL_FINGERDOWN:
            result.value = Event::TouchBegan{event.tfinger.fingerId,
                {static_cast<int>(event.tfinger.x * viewport.x),
                 static_cast<int>(event.tfinger.y * viewport.y)}};
            break;
        case SDL_FINGERMOTION:
            result.value = Event::TouchMoved{event.tfinger.fingerId,
                {static_cast<int>(event.tfinger.x * viewport.x),
                 static_cast<int>(event.tfinger.y * viewport.y)}};
            break;
        case SDL_FINGERUP:
            result.value = Event::TouchEnded{event.tfinger.fingerId,
                {static_cast<int>(event.tfinger.x * viewport.x),
                 static_cast<int>(event.tfinger.y * viewport.y)}};
            break;
        default: break;
    }
    return result;
}
std::optional<Event> RenderWindow::waitEvent()
{
    SDL_Event event{};
    if(!SDL_WaitEvent(&event)) return std::nullopt;
    SDL_PushEvent(&event);
    return pollEvent();
}
void RenderWindow::setVerticalSyncEnabled(bool enabled) { SDL_GL_SetSwapInterval(enabled ? 1 : 0); }
void RenderWindow::setFramerateLimit(unsigned int limit) { frame_limit = limit; }
void RenderWindow::setTitle(const std::string& title) { if(window) SDL_SetWindowTitle(window, title.c_str()); }
void RenderWindow::setIcon(const Image& image)
{
    const Vector2u size = image.getSize();
    if(!window || !image.getPixelsPtr() || size.x == 0 || size.y == 0) return;
    SDL_Surface* surface = SDL_CreateRGBSurfaceWithFormatFrom(
        const_cast<uint8_t*>(image.getPixelsPtr()), static_cast<int>(size.x),
        static_cast<int>(size.y), 32, static_cast<int>(size.x * 4), SDL_PIXELFORMAT_RGBA32);
    if(!surface) throw std::runtime_error(std::string("SDL_CreateRGBSurfaceFrom: ") + SDL_GetError());
    SDL_SetWindowIcon(window, surface);
    SDL_FreeSurface(surface);
}
void RenderWindow::setMouseCursor(const Cursor& cursor)
{
    if(cursor.cursor) SDL_SetCursor(cursor.cursor);
}
void RenderWindow::setMouseCursorVisible(bool visible) { SDL_ShowCursor(visible ? SDL_ENABLE : SDL_DISABLE); }
void RenderWindow::display()
{
    if(!window) return;
    SDL_GL_SwapWindow(window);
    if(frame_limit)
    {
        const uint32_t target = 1000 / frame_limit;
        const uint32_t elapsed = SDL_GetTicks() - frame_started;
        if(elapsed < target) SDL_Delay(target - elapsed);
    }
    frame_started = SDL_GetTicks();
}
void RenderWindow::resetGLStates()
{
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_SCISSOR_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}
Vector2f RenderWindow::mapPixelToCoords(Vector2i pixel) const
{
    const View view = getView();
    const Vector2u view_size = getViewportSize();
    const Vector2i offset = getViewportPosition();
    const float px = view_size.x ? static_cast<float>(pixel.x - offset.x) / view_size.x : 0.0f;
    const float py = view_size.y ? static_cast<float>(pixel.y - offset.y) / view_size.y : 0.0f;
    return {view.center.x - view.size.x * 0.5f + view.size.x * px,
            view.center.y - view.size.y * 0.5f + view.size.y * py};
}

RenderTexture::~RenderTexture()
{
    if(gl_ready)
    {
        if(depth_stencil) glDeleteRenderbuffers(1, &depth_stencil);
        if(framebuffer_id) glDeleteFramebuffers(1, &framebuffer_id);
    }
}

bool Touch::isDown(unsigned int finger)
{
    unsigned int current = 0;
    for(int device_index = 0; device_index < SDL_GetNumTouchDevices(); ++device_index)
    {
        const SDL_TouchID device = SDL_GetTouchDevice(device_index);
        const int count = SDL_GetNumTouchFingers(device);
        for(int finger_index = 0; finger_index < count; ++finger_index)
        {
            if(current++ != finger) continue;
            return SDL_GetTouchFinger(device, finger_index) != nullptr;
        }
    }
    return false;
}

void Joystick::update()
{
    if((SDL_WasInit(SDL_INIT_JOYSTICK) & SDL_INIT_JOYSTICK) == 0 &&
       SDL_InitSubSystem(SDL_INIT_JOYSTICK) != 0)
    {
        std::cerr << "SDL joystick initialization failed: " << SDL_GetError() << '\n';
        return;
    }
    SDL_JoystickEventState(SDL_ENABLE);
    const int device_count = std::max(SDL_NumJoysticks(), 0);
    for(std::size_t index = 0; index < joystick_devices.size(); ++index)
    {
        SDL_Joystick* joystick = joystick_devices[index];
        if(!joystick) continue;
        const bool still_same = index < static_cast<std::size_t>(device_count) &&
            SDL_JoystickInstanceID(joystick) == SDL_JoystickGetDeviceInstanceID(static_cast<int>(index));
        if(!still_same)
        {
            SDL_JoystickClose(joystick);
            joystick_devices[index] = nullptr;
        }
    }
    joystick_devices.resize(static_cast<std::size_t>(device_count), nullptr);
    for(int index = 0; index < device_count; ++index)
    {
        if(!joystick_devices[static_cast<std::size_t>(index)])
            joystick_devices[static_cast<std::size_t>(index)] = SDL_JoystickOpen(index);
    }
}

bool Joystick::isConnected(unsigned int index)
{
    update();
    return joystickAt(index) != nullptr;
}

bool Joystick::hasAxis(unsigned int index, Axis axis)
{
    SDL_Joystick* joystick = joystickAt(index);
    if(!joystick) return false;
    if(axis == Axis::PovX) return SDL_JoystickNumHats(joystick) > 0;
    const int axis_index = axis == Axis::X ? 0 : axis == Axis::Z ? 2 :
                           axis == Axis::U ? 3 : axis == Axis::V ? 4 : 5;
    return SDL_JoystickNumAxes(joystick) > axis_index;
}

float Joystick::getAxisPosition(unsigned int index, Axis axis)
{
    SDL_Joystick* joystick = joystickAt(index);
    if(!joystick || !hasAxis(index, axis)) return 0.0f;
    if(axis == Axis::PovX)
    {
        const Uint8 hat = SDL_JoystickGetHat(joystick, 0);
        return (hat & SDL_HAT_RIGHT) ? 100.0f : (hat & SDL_HAT_LEFT) ? -100.0f : 0.0f;
    }
    const int axis_index = axis == Axis::X ? 0 : axis == Axis::Z ? 2 :
                           axis == Axis::U ? 3 : axis == Axis::V ? 4 : 5;
    return static_cast<float>(SDL_JoystickGetAxis(joystick, axis_index)) * (100.0f / 32767.0f);
}

unsigned int Joystick::getButtonCount(unsigned int index)
{
    SDL_Joystick* joystick = joystickAt(index);
    return joystick ? static_cast<unsigned int>(std::max(SDL_JoystickNumButtons(joystick), 0)) : 0;
}

bool Joystick::isButtonPressed(unsigned int index, unsigned int button)
{
    SDL_Joystick* joystick = joystickAt(index);
    return joystick && button < static_cast<unsigned int>(std::max(SDL_JoystickNumButtons(joystick), 0)) &&
           SDL_JoystickGetButton(joystick, static_cast<int>(button)) != 0;
}

Cursor::~Cursor()
{
    if(cursor) SDL_FreeCursor(cursor);
}

Cursor::Cursor(Cursor&& other) noexcept : cursor(std::exchange(other.cursor, nullptr)) {}

Cursor& Cursor::operator=(Cursor&& other) noexcept
{
    if(this == &other) return *this;
    if(cursor) SDL_FreeCursor(cursor);
    cursor = std::exchange(other.cursor, nullptr);
    return *this;
}

std::optional<Cursor> Cursor::createFromPixels(const uint8_t* pixels, Vector2u size, Vector2u hotspot)
{
    if(!pixels || size.x == 0 || size.y == 0 || hotspot.x >= size.x || hotspot.y >= size.y)
        return std::nullopt;
    SDL_Surface* surface = SDL_CreateRGBSurfaceWithFormatFrom(
        const_cast<uint8_t*>(pixels), static_cast<int>(size.x), static_cast<int>(size.y),
        32, static_cast<int>(size.x * 4), SDL_PIXELFORMAT_RGBA32);
    if(!surface)
    {
        std::cerr << "SDL cursor surface creation failed: " << SDL_GetError() << '\n';
        return std::nullopt;
    }
    SDL_Cursor* created = SDL_CreateColorCursor(surface, static_cast<int>(hotspot.x),
                                                static_cast<int>(hotspot.y));
    SDL_FreeSurface(surface);
    if(!created)
    {
        std::cerr << "SDL color cursor creation failed: " << SDL_GetError() << '\n';
        return std::nullopt;
    }
    return Cursor(created);
}

std::optional<Cursor> Cursor::createFromSystem(Type type)
{
    SDL_SystemCursor system_cursor = type == Type::Arrow ? SDL_SYSTEM_CURSOR_ARROW : SDL_SYSTEM_CURSOR_ARROW;
    SDL_Cursor* created = SDL_CreateSystemCursor(system_cursor);
    if(!created)
    {
        std::cerr << "SDL system cursor creation failed: " << SDL_GetError() << '\n';
        return std::nullopt;
    }
    return Cursor(created);
}

}
