/**
 *     ______   _        _______  _______  _        ______  __________________
 *    (  ___ \ ( \      (  ___  )(  ____ \| \    /\(  ___ \ \__   __/\__   __/
 *    | (   ) )| (      | (   ) || (    \/|  \  / /| (   ) )   ) (      ) (   
 *    | (__/ / | |      | |   | || |      |  (_/ / | (__/ /    | |      | |   
 *    |  __ (  | |      | |   | || |      |   _ (  |  __ (     | |      | |   
 *    | (  \ \ | |      | |   | || |      |  ( \ \ | (  \ \    | |      | |   
 *    | )___) )| (____/\| (___) || (____/\|  /  \ \| )___) )___) (___   | |   
 *    |/ \___/ (_______/(_______)(_______/|_/    \/|/ \___/ \_______/   )_(   
 *                                                                            
 */


#include "Platform.hpp"

#include "../include/Game.hpp"

#include "../include/AssetManager.hpp"

#include "../include/IntroGameState.hpp"

#include "../include/ClientGameState.hpp"

#include "../include/AuthorGameState.hpp"

#include "../include/Console.hpp"

#include "../include/GameCommon.hpp"

#include "../include/ItemDataComponent.hpp"

#include <thread>

#include <string>

#include <filesystem>

#include <iostream>

int main(int argc, char* argv[])
{
    ConsoleSink::installRedirects();
    registerBuiltinItemDataComponents();

    std::cout
    << "\033[90mB\033[0m"
    << "\033[33ml\033[0m"
    << "\033[97mo\033[0m"
    << "\033[32mc\033[0m"
    << "\033[34mk\033[0m"
    << "\033[93mb\033[0m"
    << "\033[31;1mi\033[0m"
    << "\033[91mt\033[0m"
    << " " << __DATE__ << " " << __TIME__ << " build"
    << std::endl;

    std::string loadWorld;
    std::string joinAddress;
    std::string hostWorld;
    std::string nickname = "Player";

    for (int i = 1; i < argc; i++)
    {
        std::string arg = argv[i];
        if (arg == "--load")
        {
            if (i + 1 >= argc)
            {
                std::cerr << "Usage: Blockbit --load <world> [nickname]\n";
                return 1;
            }
            loadWorld = argv[++i];
            if (i + 1 < argc && argv[i + 1][0] != '-')
                nickname = argv[++i];
        }
        else if (arg == "--join")
        {
            if (i + 1 >= argc)
            {
                std::cerr << "Usage: Blockbit --join <address[:port]> [nickname]\n";
                return 1;
            }
            joinAddress = argv[++i];
            if (i + 1 < argc && argv[i + 1][0] != '-')
                nickname = argv[++i];
        }
        else if (arg == "--host")
        {
            if (i + 1 >= argc)
            {
                std::cerr << "Usage: Blockbit --host <world> [nickname]\n";
                return 1;
            }
            hostWorld = argv[++i];
            if (i + 1 < argc && argv[i + 1][0] != '-')
                nickname = argv[++i];
        }
    }

#ifdef __EMSCRIPTEN__
    // emscripten_set_main_loop_arg(..., simulate_infinite_loop = 1) unwinds
    // main's stack. Keep Game outside that stack because the browser callback
    // continues to use it after main() has yielded control to Emscripten.
    static Game game;
#else
    Game game;
#endif

    if (!joinAddress.empty())
    {
        std::string host = joinAddress;
        uint16_t port = GameServer::DEFAULT_PORT;

        auto colon = joinAddress.find(':');
        if (colon != std::string::npos)
        {
            host = joinAddress.substr(0, colon);
            std::string port_str = joinAddress.substr(colon + 1);
            try { port = static_cast<uint16_t>(std::stoi(port_str)); }
            catch (...) { port = GameServer::DEFAULT_PORT; }
        }

        std::cerr << "[main] --join " << host << ":" << port << std::endl;
        game.pushState(nullptr, std::make_unique<ClientGameState>(&game, host, port, nickname));
    }
    else if (!hostWorld.empty())
    {
        std::filesystem::path worldPath = getHomePath() / "Blockbit" / "saves" / hostWorld;
        if (std::filesystem::exists(worldPath))
        {
            std::cerr << "[main] --host " << hostWorld << " on 34500" << std::endl;
            game.pushState(nullptr, std::make_unique<ClientGameState>(&game, worldPath, GameServer::DEFAULT_PORT, nickname));
        }
        else
        {
            std::cerr << "World not found at: " << worldPath << std::endl;
            game.pushState(nullptr, std::make_unique<AuthorGameState>(&game));
        }
    }
    else if (!loadWorld.empty())
    {
        std::filesystem::path worldPath = getHomePath() / "Blockbit" / "saves" / loadWorld;
        if (std::filesystem::exists(worldPath))
        {
            try
            {
                game.pushState(nullptr, std::make_unique<ClientGameState>(&game, worldPath, 0, nickname));
            }
            catch (const std::exception& e)
            {
                std::cerr << "Failed to load world: " << e.what() << std::endl;
                game.pushState(nullptr, std::make_unique<AuthorGameState>(&game));
            }
        }
        else
        {
            std::cerr << "World not found at: " << worldPath << std::endl;
            game.pushState(nullptr, std::make_unique<AuthorGameState>(&game));
        }
    }
    else
    {
        game.pushState(nullptr, std::make_unique<AuthorGameState>(&game));
    }

    game.run();

    return 0;
}
