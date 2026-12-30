#ifndef GAME_STATE_HPP
#define GAME_STATE_HPP

#include "Platform.hpp"

class Game;

class GameState
{
private:

    bool on_top;

protected:

    Game* game;

public:

    GameState(Game* game);

    virtual void handleEvent(const bb::Event& event) = 0;
    virtual void update(float dt) = 0;
    virtual void render(bb::RenderWindow& window) = 0;

    virtual bool alwaysUpdated() const;

    virtual bool renderWhenObscured();

    virtual void onObscured();
    virtual void onRevealed();

    // OS/app lifecycle (focus loss/gain, browser tab hidden/visible). Used by
    // the client game state to resync after backgrounding.
    virtual void onAppSuspended();
    virtual void onAppResumed();

    bool onTop() const;

    virtual ~GameState() = default;
};

#endif // GAME_STATE_HPP