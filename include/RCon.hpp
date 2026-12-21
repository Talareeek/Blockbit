#ifndef RCON_HPP
#define RCON_HPP

#include "Platform.hpp"

#include "../include/GameServer.hpp"

class RCon
{
private:

    bool open = false;

public:

    void handleEvent(const bb::Event& event);
    void performImGui(GameServer& server);

};

#endif // RCON_HPP