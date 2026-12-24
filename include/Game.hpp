#ifndef GAME_HPP
#define GAME_HPP

#include "Platform.hpp"
#include "Platform.hpp"
#include <optional>
#include <vector>
#include <queue>

#include "Entity.hpp"
#include "World.hpp"
#include "GameState.hpp"
#include "Account.hpp"
#include "Console.hpp"
#include "Jukebox.hpp"
#include "SettingsWindow.hpp"

struct GameStateAction
{
    enum class TYPE {PUSH, POP} type;
    std::optional<std::unique_ptr<GameState>> state;
};

class Game
{
private:

    bb::RenderWindow window;

    unsigned int unit_size;

    uint8_t blue = 254;
    uint8_t green = 127;

    bool fullscreen = false;

    Account* account;

    std::vector<Entity> entities;

    Entity& entityWithID(uint32_t id);

    void handleBufferedStateActions();

    void handleEvents();
    void processEvent(const bb::Event& event);

    void update();

    void render();

    // Driven by bb::Event::FocusLost / FocusGained. On Android these also
    // fire as MouseLeft / MouseEntered — handle both. When !foreground we
    // skip update()/render() and block on waitEvent() so the game pauses
    // without burning battery.
    bool foreground = true;

    std::vector<std::unique_ptr<GameState>> gameStates;

    std::queue<GameStateAction> actions_queue;

    bb::Clock clock;

    float dt;

    bb::Image icon;

    bool console_visible = false;

    Console console;

    SettingsWindow settings_window;

    void applyGraphicsSettings();
    void applyAudioSettings();
    void applyPointerSettings();

#ifndef __ANDROID__
    // Keeps the custom cursor alive while the window uses it — destroying it
    // while the window has it set is undefined behavior.
    std::optional<bb::Cursor> custom_cursor;
#endif

public:

    Game();

    void run();
    void tick();

    // GAME STATES
    void pushState(GameState* sender, std::unique_ptr<GameState> state);
    void popState(GameState* sender);
    void popStates(GameState* sender, size_t amount);
    GameState& currentState();

    //ACCOUNT
    Account* getAccount() const;

    bb::RenderWindow& getWindow();

    Console& getConsole();
    SettingsWindow& getSettingsWindow();

    Jukebox jukebox;
};

#endif // GAME_HPP
