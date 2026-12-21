#ifndef ANNOUNCEMENT_STATE_HPP
#define ANNOUNCEMENT_STATE_HPP

#include "GameState.hpp"

class AnnouncementState : public GameState
{
private:

    bb::Texture background_texture;

    std::string text;

public:

    AnnouncementState(Game* game, std::string text);

    void handleEvent(const bb::Event& event) override;

    void update(float dt) override;

    void render(bb::RenderWindow& window) override;
};

#endif // ANNOUNCEMENT_STATE_HPP