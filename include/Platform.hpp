#ifndef BLOCKBIT_PLATFORM_HPP
#define BLOCKBIT_PLATFORM_HPP

#ifndef SDL_MAIN_HANDLED
#define SDL_MAIN_HANDLED
#endif
#include <SDL.h>
#ifdef __EMSCRIPTEN__
#include <GLES3/gl3.h>
#else
#include <glad/gl.h>
#endif
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <miniaudio.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <variant>
#include <vector>

struct ImFont;

namespace bb
{

template<typename T> struct Rect;

template<typename T>
struct Vector2
{
    T x{};
    T y{};

    constexpr Vector2() = default;
    constexpr Vector2(T x_value, T y_value) : x(x_value), y(y_value) {}

    template<typename U>
    constexpr explicit Vector2(const Vector2<U>& other)
        : x(static_cast<T>(other.x)), y(static_cast<T>(other.y)) {}

    template<typename U> constexpr auto operator+(const Vector2<U>& other) const
    {
        using R = std::common_type_t<T, U>;
        return Vector2<R>{static_cast<R>(x) + static_cast<R>(other.x),
                          static_cast<R>(y) + static_cast<R>(other.y)};
    }
    template<typename U> constexpr auto operator-(const Vector2<U>& other) const
    {
        using R = std::common_type_t<T, U>;
        return Vector2<R>{static_cast<R>(x) - static_cast<R>(other.x),
                          static_cast<R>(y) - static_cast<R>(other.y)};
    }
    constexpr Vector2 operator-() const { return {-x, -y}; }
    template<typename U> constexpr Vector2 operator*(U value) const
    {
        return {static_cast<T>(x * value), static_cast<T>(y * value)};
    }

    template<typename U> constexpr Vector2 operator/(U value) const
    {
        return {static_cast<T>(x / value), static_cast<T>(y / value)};
    }
    constexpr Vector2& operator+=(const Vector2& other) { x += other.x; y += other.y; return *this; }
    constexpr Vector2& operator-=(const Vector2& other) { x -= other.x; y -= other.y; return *this; }
    constexpr Vector2& operator*=(T value) { x *= value; y *= value; return *this; }
    constexpr Vector2& operator/=(T value) { x /= value; y /= value; return *this; }
    constexpr bool operator==(const Vector2&) const = default;
};

struct Angle
{
    float degrees = 0.0f;
    constexpr float asDegrees() const { return degrees; }
    constexpr operator float() const { return degrees; }
};
inline constexpr Angle degrees(float value) { return {value}; }

template<typename T, typename U>
constexpr Vector2<T> operator*(U value, const Vector2<T>& vector) { return vector * value; }

using Vector2f = Vector2<float>;
using Vector2i = Vector2<int>;
using Vector2u = Vector2<unsigned int>;

struct Color
{
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    uint8_t a = 255;

    constexpr Color() = default;
    constexpr Color(uint8_t red, uint8_t green, uint8_t blue, uint8_t alpha = 255)
        : r(red), g(green), b(blue), a(alpha) {}

    constexpr bool operator==(const Color&) const = default;

    static const Color Black;
    static const Color Blue;
    static const Color Green;
    static const Color Red;
    static const Color Transparent;
    static const Color White;
    static const Color Yellow;
};

class SoundBuffer
{
public:
    bool loadFromFile(const std::string& path);
    const std::string& getPath() const { return path; }
private:
    std::string path;
    friend class Sound;
};

class SoundSource
{
public:
    enum class Status { Stopped, Paused, Playing };
};

class Music
{
public:
    Music();
    ~Music();
    Music(const Music&) = delete;
    Music& operator=(const Music&) = delete;
    Music(Music&& other) noexcept;
    Music& operator=(Music&& other) noexcept;

    bool openFromFile(const std::string& path);
    void play();
    void pause();
    void stop();
    void setVolume(float volume);
    void setLooping(bool looping);
    SoundSource::Status getStatus() const;

private:
    struct Data;
    std::unique_ptr<Data> data;
};

class Sound
{
public:
    explicit Sound(const SoundBuffer& buffer);
    ~Sound();
    Sound(const Sound& other);
    Sound& operator=(const Sound& other);
    Sound(Sound&& other) noexcept;
    Sound& operator=(Sound&& other) noexcept;

    void play();
    void stop();
    void setVolume(float volume);
    SoundSource::Status getStatus() const;

private:
    struct Data;
    std::unique_ptr<Data> data;
};

template<typename T>
struct Rect
{
    Vector2<T> position{};
    Vector2<T> size{};

    constexpr Rect() = default;
    constexpr Rect(Vector2<T> position_value, Vector2<T> size_value)
        : position(position_value), size(size_value) {}

    constexpr bool contains(Vector2<T> point) const
    {
        return point.x >= position.x && point.y >= position.y &&
               point.x < position.x + size.x && point.y < position.y + size.y;
    }

    template<typename U>
    std::optional<Rect> findIntersection(const Rect<U>& other) const
    {
        const T left = std::max(position.x, static_cast<T>(other.position.x));
        const T top = std::max(position.y, static_cast<T>(other.position.y));
        const T right = std::min(position.x + size.x,
                                 static_cast<T>(other.position.x + other.size.x));
        const T bottom = std::min(position.y + size.y,
                                  static_cast<T>(other.position.y + other.size.y));
        if(right <= left || bottom <= top) return std::nullopt;
        return Rect{{left, top}, {right - left, bottom - top}};
    }
};

using FloatRect = Rect<float>;
using IntRect = Rect<int>;

namespace Glsl
{
using Vec2 = glm::vec2;
using Vec4 = glm::vec4;
}

enum class KeyboardKey { A, Backspace, D, Delete, E, Escape, F1, F2, F3, F4, F5, F9, F11, Grave,
                         LControl, Left, LShift, Num1, Num2, Num3, Num4, Num5, Num6,
                         Num7, Num8, Num9, Q, RControl, Right, S, Space, T, W, Unknown };

class Keyboard
{
public:
    using Key = KeyboardKey;
    static Key mapScancode(SDL_Scancode code);
    static bool isKeyPressed(Key key);
};

class Mouse
{
public:
    enum class Button { Left, Right, Middle, X1, X2 };
    static Vector2i getPosition(const class RenderWindow& window);
};

struct BlendMode
{
    enum class Equation { Add, Min };
    enum class Factor { Zero, One };
    enum class Kind { Alpha, Add, Multiply, Custom };
    Factor color_src = Factor::One;
    Factor color_dst = Factor::Zero;
    Equation color_equation = Equation::Add;
    Factor alpha_src = Factor::One;
    Factor alpha_dst = Factor::Zero;
    Equation alpha_equation = Equation::Add;
    Kind kind = Kind::Alpha;

    BlendMode() = default;
    BlendMode(Factor src, Factor dst, Equation equation = Equation::Add)
        : color_src(src), color_dst(dst), color_equation(equation),
          alpha_src(src), alpha_dst(dst), alpha_equation(equation),
          kind(src == Factor::One && dst == Factor::One ? Kind::Add : Kind::Multiply) {}
    BlendMode(Factor src, Factor dst, Equation color_eq, Factor asrc, Factor adst, Equation alpha_eq)
        : color_src(src), color_dst(dst), color_equation(color_eq),
          alpha_src(asrc), alpha_dst(adst), alpha_equation(alpha_eq),
          kind((color_eq == Equation::Add && alpha_eq == Equation::Min) ? Kind::Multiply : Kind::Custom) {}
};
inline const BlendMode BlendAdd{BlendMode::Factor::One, BlendMode::Factor::One};
inline const BlendMode BlendMultiply{
    BlendMode::Factor::Zero, BlendMode::Factor::One, BlendMode::Equation::Add,
    BlendMode::Factor::One, BlendMode::Factor::One, BlendMode::Equation::Min};

class Clock
{
public:
    Clock();
    struct Time
    {
        float value = 0.0f;
        constexpr float asSeconds() const { return value; }
        constexpr operator float() const { return value; }
    };
    Time restart();
    Time getElapsedTime() const;
    void stop();

private:
    std::chrono::steady_clock::time_point started;
    std::chrono::steady_clock::duration stopped_duration{};
    bool stopped = false;
};

inline float seconds(float value) { return value; }

enum class PrimitiveType { Triangles, TriangleStrip, LineStrip };

struct Vertex
{
    Vector2f position{};
    Color color{};
    Vector2f texCoords{};
};

class VertexArray
{
public:
    explicit VertexArray(PrimitiveType type = PrimitiveType::Triangles, std::size_t count = 0);
    ~VertexArray();
    VertexArray(const VertexArray& other);
    VertexArray& operator=(const VertexArray& other);
    VertexArray(VertexArray&& other) noexcept;
    VertexArray& operator=(VertexArray&& other) noexcept;

    void clear();
    void append(const Vertex& vertex);
    void resize(std::size_t count) { vertices.resize(count); dirty = true; }
    std::size_t getVertexCount() const { return vertices.size(); }
    Vertex& operator[](std::size_t index) { return vertices[index]; }
    const Vertex& operator[](std::size_t index) const { return vertices[index]; }
    PrimitiveType getPrimitiveType() const { return primitive; }
    const std::vector<Vertex>& data() const { return vertices; }

private:
    friend class RenderContext;
    void upload();
    void release();

    PrimitiveType primitive;
    std::vector<Vertex> vertices;
    GLuint vao = 0;
    GLuint vbo = 0;
    bool dirty = true;
};

class Texture
{
public:
    Texture();
    explicit Texture(Vector2u size);
    explicit Texture(const Texture& texture);
    ~Texture() = default;
    Texture& operator=(const Texture&) = default;
    Texture(Texture&&) noexcept = default;
    Texture& operator=(Texture&&) noexcept = default;

    bool loadFromFile(const std::string& path);
    bool loadFromImage(const class Image& image);
    void update(const uint8_t* pixels);
    void update(const uint8_t* pixels, Vector2u size, Vector2u destination);
    void update(const class RenderWindow& window);
    void setRepeated(bool repeated);
    void setSmooth(bool smooth);
    Vector2u getSize() const;
    class Image copyToImage() const;
    GLuint getNativeHandle() const;

private:
    struct Data;
    std::shared_ptr<Data> data;
    friend class RenderContext;
    friend class RenderTexture;
};

class Image
{
public:
    Image() = default;
    Image(Vector2u size, Color color);
    Image(Vector2u size, const uint8_t* pixels);
    bool loadFromFile(const std::string& path);
    bool saveToFile(const std::filesystem::path& path) const;
    bool copy(const Image& source, Vector2u destination, IntRect source_rect);
    Vector2u getSize() const { return size; }
    Color getPixel(Vector2u pixel) const;
    void setPixel(Vector2u pixel, Color color);
    const uint8_t* getPixelsPtr() const { return pixels.data(); }

private:
    Vector2u size{};
    std::vector<uint8_t> pixels;
    friend class Texture;
};

class Shader
{
public:
    enum class Type { Fragment };
    static constexpr int CurrentTexture = 0;

    Shader() = default;
    ~Shader();
    Shader(const Shader&) = delete;
    Shader& operator=(const Shader&) = delete;
    Shader(Shader&& other) noexcept;
    Shader& operator=(Shader&& other) noexcept;

    bool loadFromFile(const std::string& path, Type type);
    void setUniform(const std::string& name, float value);
    void setUniform(const std::string& name, int value);
    void setUniform(const std::string& name, Glsl::Vec2 value);
    void setUniform(const std::string& name, Glsl::Vec4 value);
    GLuint program() const { return program_id; }

private:
    GLuint program_id = 0;
    friend class RenderContext;
};

enum class State { Windowed, Fullscreen };

struct VideoMode
{
    Vector2u size{};
    explicit VideoMode(Vector2u dimensions) : size(dimensions) {}
    static VideoMode getDesktopMode();
};

class View
{
public:
    View() = default;
    explicit View(FloatRect rect);
    View(Vector2f center, Vector2f size);
    Vector2f getSize() const { return size; }
    Vector2f getCenter() const { return center; }
    void setSize(Vector2f value) { size = value; }
    void setCenter(Vector2f value) { center = value; }
    void setViewport(FloatRect value) { viewport_area = value; }
    FloatRect getViewport() const { return viewport_area; }

private:
    Vector2f center{};
    Vector2f size{1.0f, 1.0f};
    FloatRect viewport_area{{0.0f, 0.0f}, {1.0f, 1.0f}};
    friend class RenderContext;
    friend class RenderWindow;
    friend class RenderTexture;
};

class Transform
{
public:
    Transform() = default;
    void translate(Vector2f value);
    void scale(Vector2f value);
    Vector2f transformPoint(Vector2f point) const;
    const glm::mat4& matrix() const { return value; }
private:
    glm::mat4 value{1.0f};
};

class RenderStates
{
public:
    Shader* shader = nullptr;
    const Texture* texture = nullptr;
    BlendMode blendMode{};
    Transform transform{};
};

class Sprite
{
public:
    Sprite() = default;
    explicit Sprite(const Texture& texture);
    void setTexture(const Texture* value) { texture = value; }
    void setTexture(const Texture& value) { texture = &value; }
    void setPosition(Vector2f value) { position = value; }
    void setSize(Vector2f value);
    void setOrigin(Vector2f value) { origin = value; }
    void setScale(Vector2f value) { scale = value; }
    void setRotation(float value) { rotation = value; }
    void setColor(Color value) { color = value; }
    void setTextureRect(IntRect value) { texture_rect = value; }
    IntRect getTextureRect() const;
    FloatRect getGlobalBounds() const;
    FloatRect getLocalBounds() const;
    const Texture* getTexture() const { return texture; }

private:
    const Texture* texture = nullptr;
    Vector2f position{};
    Vector2f origin{};
    Vector2f scale{1.0f, 1.0f};
    float rotation = 0.0f;
    Color color{Color::White};
    std::optional<IntRect> texture_rect;
    friend class RenderContext;
};

class RectangleShape
{
public:
    explicit RectangleShape(Vector2f size = {});
    void setPosition(Vector2f value) { position = value; }
    void setOrigin(Vector2f value) { origin = value; }
    void setSize(Vector2f value) { size = value; }
    void setScale(Vector2f value) { scale = value; }
    void setFillColor(Color value) { fill = value; }
    void setOutlineColor(Color value) { outline = value; }
    void setOutlineThickness(float value) { outline_thickness = value; }
    void setTexture(const Texture* value) { texture = value; }
    void setTextureRect(IntRect value) { texture_rect = value; }
    void setRotation(float value) { rotation = value; }
    const Texture* getTexture() const { return texture; }
    Vector2f getSize() const { return size; }
    FloatRect getGlobalBounds() const;

private:
    Vector2f size{};
    Vector2f position{};
    Vector2f origin{};
    Vector2f scale{1.0f, 1.0f};
    Color fill{Color::White};
    Color outline{Color::Transparent};
    float outline_thickness = 0.0f;
    const Texture* texture = nullptr;
    std::optional<IntRect> texture_rect;
    float rotation = 0.0f;
    friend class RenderContext;
};

class CircleShape
{
public:
    explicit CircleShape(float radius = 0.0f, unsigned int point_count = 30);
    void setPosition(Vector2f value) { position = value; }
    void setOrigin(Vector2f value) { origin = value; }
    void setFillColor(Color value) { fill = value; }
    void setOutlineColor(Color value) { outline = value; }
    void setOutlineThickness(float value) { outline_thickness = value; }
    void setRotation(float value) { rotation = value; }

private:
    float radius = 0.0f;
    unsigned int point_count = 30;
    Vector2f position{};
    Color fill{Color::White};
    Color outline{Color::Transparent};
    float outline_thickness = 0.0f;
    float rotation = 0.0f;
    Vector2f origin{};
    friend class RenderContext;
};

class Font
{
public:
    bool openFromFile(const std::string& path);
    ::ImFont* nativeFont() const { return font; }
private:
    ::ImFont* font = nullptr;
    friend class Text;
};

class Text
{
public:
    Text(const Font& font, std::string value, unsigned int character_size);
    void setPosition(Vector2f value) { position = value; }
    void setString(std::string value) { this->value = std::move(value); }
    void setScale(Vector2f value) { scale = value; }
    const std::string& getString() const { return value; }
    Vector2f getPosition() const { return position; }
    float getCharacterPosition(std::size_t index) const;
    void setFillColor(Color value) { color = value; }
    void setOutlineColor(Color value) { outline_color = value; }
    void setOutlineThickness(float value) { outline_thickness = value; }
    void setOrigin(Vector2f value) { origin = value; }
    FloatRect getLocalBounds() const;
    FloatRect getGlobalBounds() const;

private:
    const Font* font;
    std::string value;
    unsigned int character_size;
    Vector2f position{};
    Vector2f origin{};
    Vector2f scale{1.0f, 1.0f};
    Color color{Color::White};
    Color outline_color{Color::Black};
    float outline_thickness = 0.0f;
    friend class RenderContext;
};

class Event
{
public:
    struct Closed {};
    struct FocusGained {};
    struct FocusLost {};
    struct MouseEntered {};
    struct MouseLeft {};
    struct KeyPressed { KeyboardKey code{}; };
    struct MouseButtonPressed { Mouse::Button button{}; Vector2i position{}; };
    struct MouseButtonReleased { Mouse::Button button{}; Vector2i position{}; };
    struct MouseMoved { Vector2i position{}; };
    struct MouseWheelScrolled { float delta = 0.0f; Vector2i position{}; };
    struct Resized { Vector2u size{}; };
    struct TextEntered { char32_t unicode = 0; };
    struct TouchBegan { int64_t finger = 0; Vector2i position{}; };
    struct TouchMoved { int64_t finger = 0; Vector2i position{}; };
    struct TouchEnded { int64_t finger = 0; Vector2i position{}; };

    Event() = default;
    template<typename T> explicit Event(T value) : value(std::move(value)) {}
    template<typename T> bool is() const { return std::holds_alternative<T>(value); }
    template<typename T> const T* getIf() const { return std::get_if<T>(&value); }
    const SDL_Event& nativeEvent() const { return native; }

private:
    using Storage = std::variant<std::monostate, Closed, FocusGained, FocusLost, MouseEntered,
        MouseLeft, KeyPressed, MouseButtonPressed, MouseButtonReleased, MouseMoved,
        MouseWheelScrolled, Resized, TextEntered, TouchBegan, TouchMoved, TouchEnded>;
    Storage value;
    SDL_Event native{};
    friend class RenderWindow;
};

class RenderContext
{
public:
    glm::mat4 view{1.0f};
    glm::mat4 projection{1.0f};
    GLuint framebuffer = 0;
    Vector2u viewport{};

    void bind() const;
    void clear(Color color);
    Vector2u getSize() const { return viewport; }
    Vector2u getViewportSize() const { return active_viewport; }
    Vector2i getViewportPosition() const { return viewport_offset; }
    void setView(const View& view);
    View getView() const { return current_view; }
    void setTextRenderingEnabled(bool enabled) { text_rendering_enabled = enabled; }
    void setMatrices(const glm::mat4& view_matrix, const glm::mat4& projection_matrix)
    {
        view = view_matrix;
        projection = projection_matrix;
    }

    void draw(const VertexArray& vertices, const RenderStates& states = {});
    void draw(const Sprite& sprite, const Shader* shader = nullptr);
    void draw(const RectangleShape& shape, const Shader* shader = nullptr);
    void draw(const CircleShape& shape);
    void draw(const Text& text);

private:
    View current_view{};
    Vector2u active_viewport{};
    Vector2i viewport_offset{};
    bool text_rendering_enabled = true;
    void updateMatrices();
};

class RenderWindow : public RenderContext
{
public:
    RenderWindow() = default;
    ~RenderWindow();
    RenderWindow(const RenderWindow&) = delete;
    RenderWindow& operator=(const RenderWindow&) = delete;

    void create(VideoMode mode, const std::string& title, State state = State::Windowed);
    void setMode(VideoMode mode, State state);
    void close();
    bool isOpen() const { return window != nullptr; }
    std::optional<class Event> pollEvent();
    std::optional<class Event> waitEvent();
    void setVerticalSyncEnabled(bool enabled);
    void setFramerateLimit(unsigned int limit);
    void setTitle(const std::string& title);
    void setIcon(const Image& image);
    View getDefaultView() const
    {
        return View(FloatRect{{0.0f, 0.0f},
            {static_cast<float>(viewport.x), static_cast<float>(viewport.y)}});
    }
    void setMouseCursor(const class Cursor& cursor);
    void setMouseCursorVisible(bool visible);
    void clear(Color color = Color::Black) { RenderContext::clear(color); }
    void display();
    void resetGLStates();
    Vector2f mapPixelToCoords(Vector2i pixel) const;
    SDL_Window* nativeWindow() const { return window; }
    SDL_GLContext nativeContext() const { return gl_context; }

private:
    SDL_Window* window = nullptr;
    SDL_GLContext gl_context = nullptr;
    unsigned int frame_limit = 0;
    uint64_t frame_started = 0;
};

class RenderTexture : public RenderContext
{
public:
    RenderTexture() = default;
    explicit RenderTexture(Vector2u size);
    ~RenderTexture();
    RenderTexture(const RenderTexture&) = delete;
    RenderTexture& operator=(const RenderTexture&) = delete;
    RenderTexture(RenderTexture&& other) noexcept;
    RenderTexture& operator=(RenderTexture&& other) noexcept;

    bool create(Vector2u size);
    void clear(Color color = Color::Transparent);
    void display();
    Image copyToImage() const;
    Texture& getTexture() { return texture; }
    const Texture& getTexture() const { return texture; }

private:
    GLuint framebuffer_id = 0;
    GLuint depth_stencil = 0;
    Texture texture;
};
class Touch
{
public:
    static bool isDown(unsigned int finger);
};

class Joystick
{
public:
    enum class Axis { X, Z, U, V, R, PovX };
    static constexpr unsigned int Count = 16;
    static constexpr unsigned int ButtonCount = 32;
    static void update();
    static bool isConnected(unsigned int index);
    static bool hasAxis(unsigned int index, Axis axis);
    static float getAxisPosition(unsigned int index, Axis axis);
    static unsigned int getButtonCount(unsigned int index);
    static bool isButtonPressed(unsigned int index, unsigned int button);
};

class Cursor
{
public:
    enum class Type { Arrow };
    Cursor() = default;
    explicit Cursor(SDL_Cursor* value) : cursor(value) {}
    ~Cursor();
    Cursor(const Cursor&) = delete;
    Cursor& operator=(const Cursor&) = delete;
    Cursor(Cursor&& other) noexcept;
    Cursor& operator=(Cursor&& other) noexcept;
    static std::optional<Cursor> createFromPixels(const uint8_t* pixels, Vector2u size, Vector2u hotspot);
    static std::optional<Cursor> createFromSystem(Type type);

private:
    SDL_Cursor* cursor = nullptr;
    friend class RenderWindow;
};

}

using KeyboardKey = bb::KeyboardKey;

#endif
