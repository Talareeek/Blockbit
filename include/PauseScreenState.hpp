#ifndef PAUSE_SCREEN_HPP
#define PAUSE_SCREEN_HPP

#include "GameState.hpp"
#include "TextButton.hpp"

#include "Platform.hpp"

class ClientGameState;

class PauseScreenState : public GameState
{
private:

    ClientGameState* client_state = nullptr;

    bb::Texture blockbit_logo;

    TextButton resume;
    TextButton settings;
    TextButton save_world;
    TextButton leave;

    bool has_local_server = false;
    bool save_feedback = false;
    float save_feedback_timer = 0.0f;

public:

    PauseScreenState(Game* game, ClientGameState* client_state);

    void handleEvent(const bb::Event& event) override;
    void update(float dt) override;
    void render(bb::RenderWindow& window) override;
};

#endif // PAUSE_SCREEN_HPP
