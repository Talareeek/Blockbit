#include "../include/Command.hpp"

#include "../include/World.hpp"
#include "../include/GameCommon.hpp"
#include "../include/Entity.hpp"
#include "../include/TransformComponent.hpp"
#include "../include/AIComponent.hpp"
#include "../include/HealthComponent.hpp"
#include "../include/RenderComponent.hpp"
#include "../include/PhysicsComponent.hpp"
#include "../include/AnimationComponent.hpp"
#include "../include/ExplosiveComponent.hpp"
#include "../include/PlayerControlledComponent.hpp"
#include "../include/InventoryComponent.hpp"
#include "../include/GameServer.hpp"
#include "../include/Item.hpp"
#include "../include/GameRegistries.hpp"
#include "../include/ItemInstance.hpp"
#include "../include/ItemDataComponents.hpp"
#include "../include/Prefab.hpp"
#include "../include/ContentProfiles.hpp"
#include "../include/ServerWorld.hpp"
#include "../include/Notification.hpp"

#ifndef HEADLESS_BUILD
#include "../include/Game.hpp"
#include "../include/BlockAtlas.hpp"
#endif

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace
{
    // Splits a command line into tokens honoring double-quoted substrings so
    // multi-word item names ("iron ore") survive /give parsing.
    std::vector<std::wstring> tokenize(const std::wstring& line)
    {
        std::vector<std::wstring> tokens;
        std::wstring current;
        bool in_quotes = false;

        for (wchar_t c : line)
        {
            if (c == L'"') { in_quotes = !in_quotes; continue; }

            if (!in_quotes && (c == L' ' || c == L'\t' || c == L'\n' || c == L'\r'))
            {
                if (!current.empty()) { tokens.push_back(std::move(current)); current.clear(); }
            }
            else
            {
                current.push_back(c);
            }
        }

        if (!current.empty()) tokens.push_back(std::move(current));
        return tokens;
    }

    std::string wtoutf8(const std::wstring& ws)
    {
        // Narrow conversion — the project is ASCII-only for item names and
        // nicknames, so a byte copy is safe here.
        return std::string(ws.begin(), ws.end());
    }

    std::wstring utf8tow(const std::string& s)
    {
        return std::wstring(s.begin(), s.end());
    }

    void requireArgs(const std::vector<std::wstring>& tokens, size_t min, const char* usage)
    {
        if (tokens.size() < min) throw CommandException{usage};
    }

    uint32_t parseUInt(const std::wstring& s, const char* field)
    {
        try
        {
            size_t pos = 0;
            unsigned long long v = std::stoull(s, &pos);
            if (pos != s.size()) throw CommandException{std::string(field) + ": not an integer"};
            return static_cast<uint32_t>(v);
        }
        catch (const std::exception&)
        {
            throw CommandException{std::string(field) + ": not a valid integer"};
        }
    }

    float parseFloat(const std::wstring& s, const char* field)
    {
        try
        {
            size_t pos = 0;
            float v = std::stof(s, &pos);
            if (pos != s.size()) throw CommandException{std::string(field) + ": not a number"};
            return v;
        }
        catch (const std::exception&)
        {
            throw CommandException{std::string(field) + ": not a valid number"};
        }
    }

    // Everything after the n-th token (0-indexed), joined back with single
    // spaces — used for kick/ban reasons that may legitimately contain spaces.
    std::string joinRest(const std::vector<std::wstring>& tokens, size_t start)
    {
        std::string out;
        for (size_t i = start; i < tokens.size(); i++)
        {
            if (i > start) out += ' ';
            out += wtoutf8(tokens[i]);
        }
        return out;
    }

    std::string actingNickname(const CommandContext& ctx)
    {
        auto n = ctx.senderNickname();
        return n.empty() ? "<console>" : n;
    }

    GameServer& requireServer(CommandContext& ctx)
    {
        GameServer* s = ctx.server();
        if (!s) throw CommandException{"This command can only be run on the server."};
        return *s;
    }
}

std::unordered_map<std::wstring, Command> commandDatabase =
{
    {L"help", {false, false, false,
        [](std::wstring /*command*/, CommandContext& context)
        {
            context.reply(L"Available commands", bb::Color::Green);

            for(auto& [key, value] : commandDatabase)
            {
                context.reply(L"\t" + key, bb::Color::Green);
            }
        }
    }},

    {L"echo", {false, false, false,
        [](std::wstring command, CommandContext& context)
        {
            if (command.size() > 5) context.reply(command.substr(5));
        }
    }},

    {L"notify", {false, false, true,
        [](std::wstring command, CommandContext& context)
        {
            const auto tokens = tokenize(command);
            constexpr const char* usage =
                "Usage: /notify [--time <seconds>] [--priority <true|false>] <message>";

            float duration = 5.0f;
            bool important = false;
            size_t message_start = 1;
            while (message_start < tokens.size())
            {
                const std::wstring& option = tokens[message_start];
                if (option != L"--time" && option != L"--priority") break;
                if (message_start + 1 >= tokens.size())
                    throw CommandException{usage};

                const std::wstring& value = tokens[message_start + 1];
                if (option == L"--time")
                {
                    duration = parseFloat(value, "time");
                    if (!std::isfinite(duration) || duration <= 0.0f)
                        throw CommandException{"Notification time must be a finite number greater than zero."};
                }
                else if (value == L"true" || value == L"1")
                {
                    important = true;
                }
                else if (value == L"false" || value == L"0")
                {
                    important = false;
                }
                else
                {
                    throw CommandException{"Priority must be true or false."};
                }

                message_start += 2;
            }

            if (message_start >= tokens.size())
                throw CommandException{usage};

            std::wstring wide_message;
            for (size_t i = message_start; i < tokens.size(); ++i)
            {
                if (i > message_start) wide_message += L' ';
                wide_message += tokens[i];
            }

            GameServer& server = requireServer(context);
            const std::string message = wstringToString(wide_message);
            server.sendNotificationToAll(Notification{message, duration, important});
            context.reply(L"Notification sent to all players.");
        }
    }},

    {L"chunk", {false, false, true,
        [](std::wstring command, CommandContext& context)
        {
            const auto tokens = tokenize(command);
            requireArgs(tokens, 2, "Usage: /chunk <chunk_position>");
            int chunk_position;
            try
            {
                size_t parsed = 0;
                chunk_position = std::stoi(tokens[1], &parsed);
                if (parsed != tokens[1].size()) throw std::invalid_argument("trailing characters");
            }
            catch (const std::exception&)
            {
                throw CommandException{"chunk_position must be an integer."};
            }

            World* world = context.world();
            if (!world) throw CommandException{"This command requires a world."};
            auto* server_world = dynamic_cast<ServerWorld*>(world);
            if (!server_world) throw CommandException{"Chunk status is only available on the server."};

            const auto chunk_it = world->getChunks().find(chunk_position);
            if (chunk_it == world->getChunks().end())
            {
                const bool saved = server_world->hasChunkFile(chunk_position);
                context.reply(L"Chunk " + std::to_wstring(chunk_position) + L": " +
                    (saved ? L"unloaded (save file exists; detailed data unavailable until loaded)."
                           : L"not loaded; no save file exists."), bb::Color::Yellow);
                return;
            }

            const Chunk& chunk = chunk_it->second;
            const auto stateName = [](ChunkState state) -> const wchar_t*
            {
                switch (state)
                {
                    case ChunkState::Loaded: return L"loaded";
                    case ChunkState::Lazy: return L"lazy";
                    default: return L"unloaded";
                }
            };
            const auto biomeName = [](Biome biome) -> const wchar_t*
            {
                switch (biome)
                {
                    case Biome::Plains: return L"Plains"; case Biome::Forest: return L"Forest";
                    case Biome::Ocean: return L"Ocean"; case Biome::Desert: return L"Desert";
                    case Biome::Savanna: return L"Savanna"; case Biome::Mountains: return L"Mountains";
                    case Biome::Snow: return L"Snow"; case Biome::Jungle: return L"Jungle";
                    case Biome::Taiga: return L"Taiga"; case Biome::SnowyTaiga: return L"SnowyTaiga";
                    case Biome::GiantTaiga: return L"GiantTaiga";
                }
                return L"Unknown";
            };

            context.reply(L"Chunk " + std::to_wstring(chunk_position) + L" status: " +
                stateName(server_world->chunkState(chunk_position)));
            context.reply(std::wstring(L"generated=") + (chunk.generated ? L"true" : L"false") +
                L", dirty=" + (chunk.dirty ? L"true" : L"false") +
                L", meshDirty=" + (chunk.meshDirty ? L"true" : L"false") +
                L", entities=" + std::to_wstring(chunk.entity_ids.size()) +
                L", blockEntities=" + std::to_wstring(chunk.block_entities.size()) +
                L", pendingSpawns=" + std::to_wstring(chunk.pending_spawns.size()));

            std::map<std::pair<BlockKey, uint16_t>, size_t> block_counts;
            for (int y = 0; y < CHUNK_HEIGHT; ++y)
                for (int x = 0; x < CHUNK_WIDTH; ++x)
                    ++block_counts[{chunk.blocks[y][x].id, chunk.blocks[y][x].metadata}];
            context.reply(L"Blocks (" + std::to_wstring(CHUNK_WIDTH * CHUNK_HEIGHT) + L" cells):");
            for (const auto& [block, count] : block_counts)
            {
                const auto [key, metadata] = block;
                const std::string& name = key;
                context.reply(L"  " + utf8tow(name) + L" metadata=" + std::to_wstring(metadata) +
                    L" x " + std::to_wstring(count));
            }

            for (const UUID& id : chunk.entity_ids)
                context.reply(L"Entity: " + utf8tow(id.toString()));

            context.reply(L"Columns (x, biome, temperature, humidity, continentalness, erosion, weirdness):");
            for (int x = 0; x < CHUNK_WIDTH; ++x)
            {
                const Climate& c = chunk.climates[x];
                std::wostringstream line;
                line << L"  " << x << L": " << biomeName(chunk.biomes[x]) << L", "
                     << c.temperature << L", " << c.humidity << L", " << c.continentalness
                     << L", " << c.erosion << L", " << c.weirdness;
                context.reply(line.str());
            }

            context.reply(std::wstring(L"Lighting: initialized=") + (chunk.light.initialized ? L"true" : L"false") +
                L", textureDirty=" + (chunk.light.texture_dirty ? L"true" : L"false") +
                L", blockLightCells=" + std::to_wstring(chunk.light.block_light.size()) +
                L", skyLightCells=" + std::to_wstring(chunk.light.sky_light.size()));
            for (const auto& [local, entity] : chunk.block_entities)
                if (entity)
                    context.reply(L"Block entity at local (" + std::to_wstring(local % CHUNK_WIDTH) + L", " +
                        std::to_wstring(local / CHUNK_WIDTH) + L"), type=" +
                        std::to_wstring(static_cast<uint32_t>(entity->typeId())));
            for (const auto& spawn : chunk.pending_spawns)
                context.reply(L"Pending spawn: " + utf8tow(spawn.prefab) + L" at (" +
                    std::to_wstring(spawn.position.x) + L", " + std::to_wstring(spawn.position.y) + L")");
        }
    }},

    {L"say", {false, false, true,
        [](std::wstring command, CommandContext& context)
        {
            auto tokens = tokenize(command);
            requireArgs(tokens, 2, "Usage: /say \"<message>\"");

            GameServer& server = requireServer(context);

            std::wstring message;
            for (size_t i = 1; i < tokens.size(); i++)
            {
                if (i > 1) message += L' ';
                message += tokens[i];
            }

            std::string sender = actingNickname(context);
            std::wstring nickname = (sender == "<console>") ? L"Server" : utf8tow(sender);

            server.sendChat(nickname, message);
        }
    }},

#ifndef HEADLESS_BUILD
    {L"export_block_atlas", {false, false, false,
        [](std::wstring /*command*/, CommandContext& context)
        {
            bb::Image image = BlockAtlas::getTexture().copyToImage();

            if(!image.saveToFile(getHomePath() / "Blockbit" / ("blockatlas_" + std::to_string(std::time(nullptr)) + ".png")))
            {
                context.reply(L"BlockAtlas export failed!", bb::Color::Red);
            }
            else
            {
                context.reply(L"BlockAtlas exported", bb::Color::Green);
            }
        }
    }},

    {L"am_loaded_textures", {false, false, false,
        [](std::wstring /*command*/, CommandContext& context)
        {
            for(auto& [key, texture] : AssetManager::game_textures)
            {
                context.reply(stringToWstring(gameRegistries().textures.keyOf(static_cast<uint16_t>(key))) + L" - " + std::to_wstring(key));
            }
        }
    }},

    {L"max-fps", {true, false, false,
        [](std::wstring command, CommandContext& context)
        {
            Game* game = context.game();
            std::wistringstream stream(command);

            std::wstring trash;
            stream >> trash;

            int max_fps;
            stream >> max_fps;

            if(!stream) return;

            game->getWindow().setFramerateLimit(max_fps);

            context.reply(L"Framerate limit set to: " + std::to_wstring(max_fps));
        }
    }},

    {L"v-sync", {true, false, false,
        [](std::wstring command, CommandContext& context)
        {
            Game* game = context.game();
            std::wistringstream stream(command);

            std::wstring trash;
            stream >> trash;

            bool vsync;
            stream >> vsync;

            if(!stream) return;

            game->getWindow().setVerticalSyncEnabled(vsync);

            context.reply(L"V-Sync set to " + std::wstring((vsync) ? L"true" : L"false"));
        }
    }},

    {L"open", {true, false, false,
        [](std::wstring command, CommandContext& context)
        {
            auto tokens = tokenize(command);
            requireArgs(tokens, 2, "Usage: /open settings");

            const std::wstring& target = tokens[1];

            if (target == L"settings")
            {
                context.game()->getSettingsWindow().show();
                context.reply(L"Opened settings");
            }
            else
            {
                throw CommandException{"Unknown target. Usage: open settings"};
            }
        }
    }},
#endif

    {L"exit", {false, false, false,
        [](std::wstring /*command*/, CommandContext& /*context*/)
        {
            exit(0);
        }
    }},

    {L"terminate", {false, false, false,
        [](std::wstring /*command*/, CommandContext& /*context*/)
        {
            std::terminate();
        }
    }},

    //
    // ---- Gameplay commands ----
    //

    {L"tp", {false, true, false,
        [](std::wstring command, CommandContext& context)
        {
            auto tokens = tokenize(command);
            requireArgs(tokens, 3, "Usage: /tp <nickname> <nickname>  |  /tp <nickname> <x> <y>");

            GameServer& server = requireServer(context);
            World& world = *context.world();

            std::string target_nick = wtoutf8(tokens[1]);

            if (!context.senderIsOperator() && !context.senderNickname().empty()
                && target_nick != context.senderNickname())
            {
                throw CommandException{"Only operators can teleport other players."};
            }

            auto target_entity = server.findEntityByNickname(target_nick);
            if (!target_entity.has_value())
                throw CommandException{"Player not online: " + target_nick};

            Entity& target = world.getEntity(*target_entity);
            if (!target.hasComponent<TransformComponent>())
                throw CommandException{"Target player has no position."};

            bb::Vector2<double> destination;

            if (tokens.size() == 3)
            {
                std::string dest_nick = wtoutf8(tokens[2]);
                auto dest_entity = server.findEntityByNickname(dest_nick);
                if (!dest_entity.has_value())
                    throw CommandException{"Destination player not online: " + dest_nick};

                Entity& dest = world.getEntity(*dest_entity);
                if (!dest.hasComponent<TransformComponent>())
                    throw CommandException{"Destination player has no position."};

                destination = dest.getComponent<TransformComponent>().position;
            }
            else
            {
                destination.x = static_cast<double>(parseFloat(tokens[2], "x"));
                destination.y = static_cast<double>(parseFloat(tokens[3], "y"));
            }

            auto& transform = target.getComponent<TransformComponent>();
            transform.teleport(destination, server.getTick());

            std::wostringstream msg;
            msg << L"Teleported " << utf8tow(target_nick)
                << L" to (" << destination.x << L", " << destination.y << L")";
            context.reply(msg.str());
        }
    }},

    {L"give", {false, true, true,
        [](std::wstring command, CommandContext& context)
        {
            auto tokens = tokenize(command);
            requireArgs(tokens, 3, "Usage: /give <nickname> <item-id|item-name> [count]");

            GameServer& server = requireServer(context);
            World& world = *context.world();

            std::string target_nick = wtoutf8(tokens[1]);

            auto target_entity = server.findEntityByNickname(target_nick);
            if (!target_entity.has_value())
                throw CommandException{"Player not online: " + target_nick};

            Entity& target = world.getEntity(*target_entity);
            if (!target.hasComponent<InventoryComponent>())
                throw CommandException{"Target has no inventory."};

            std::string item_name = wtoutf8(tokens[2]);
            // Pack items are keyed by their canonical namespaced ID. Keep the
            // display-name lookup as a convenience for existing commands.
            std::optional<ItemKey> item_id;
            if (itemDatabase.find(item_name) != itemDatabase.end())
                item_id = item_name;
            else
                item_id = findItemIdByName(item_name);
            if (!item_id.has_value())
                throw CommandException{"Unknown item: " + item_name};

            uint32_t quantity = 1;
            if (tokens.size() >= 4) quantity = parseUInt(tokens[3], "count");
            if (quantity == 0) throw CommandException{"Count must be at least 1."};

            auto& inv_component = target.getComponent<InventoryComponent>();
            bool fully_added = addItem(inv_component.inventory, *item_id, quantity);
            inv_component.markModified(server.getTick());

            std::wostringstream msg;
            msg << L"Gave " << quantity << L"x " << utf8tow(itemDatabase[*item_id].name)
                << L" to " << utf8tow(target_nick);
            if (!fully_added) msg << L" (inventory full — some items dropped)";
            context.reply(msg.str());
        }
    }},

    {L"spawn", {false, true, true,
        [](std::wstring command, CommandContext& context)
        {
            auto tokens = tokenize(command);
            requireArgs(tokens, 4, "Usage: /spawn <prefab-id> <x> <y>");

            const std::string prefab_id = wtoutf8(tokens[1]);
            auto& prefabs = gameRegistries().prefabs;
            auto prefab = prefabs.find(prefab_id);
            if (prefab == prefabs.end())
                throw CommandException{"Unknown prefab ID: " + prefab_id};

            const double x = parseFloat(tokens[2], "x");
            const double y = parseFloat(tokens[3], "y");
            Entity entity = prefab->second.cloneAs(generateUUID());
            auto& transform = entity.getComponent<TransformComponent>();
            transform.position = {x, y};
            transform.previous_position = {x, y};
            transform.render_position = {x, y};
            context.world()->addEntity(std::move(entity));
        }
    }},

    {L"magicbottle", {false, true, true,
        [](std::wstring command, CommandContext& context)
        {
            auto tokens = tokenize(command);
            requireArgs(tokens, 3, "Usage: /magicbottle <nickname> <effect> [duration_seconds=30] [magnitude=1] [count=1]");

            GameServer& server = requireServer(context);
            World& world = *context.world();

            std::string target_nick = wtoutf8(tokens[1]);
            auto target_entity = server.findEntityByNickname(target_nick);
            if (!target_entity.has_value())
                throw CommandException{"Player not online: " + target_nick};

            Entity& target = world.getEntity(*target_entity);
            if (!target.hasComponent<InventoryComponent>())
                throw CommandException{"Target has no inventory."};

            const std::wstring& effect_name = tokens[2];
            EffectID effect = EffectID::None;
            if      (effect_name == L"speed")                effect = EffectID::Speed;
            else if (effect_name == L"jump_boost")           effect = EffectID::JumpBoost;
            else if (effect_name == L"regeneration")         effect = EffectID::Regeneration;
            else if (effect_name == L"poison")               effect = EffectID::Poison;
            else if (effect_name == L"burning")              effect = EffectID::Burning;
            else if (effect_name == L"starving")             effect = EffectID::Starving;
            else if (effect_name == L"boundary_distortion") effect = EffectID::BoundaryDistortion;
            else throw CommandException{"Unknown effect. Supported: speed, jump_boost, regeneration, poison, burning, starving, boundary_distortion."};

            float duration = 30.0f;
            if (tokens.size() >= 4) duration = static_cast<float>(parseUInt(tokens[3], "duration_seconds"));
            if (duration <= 0.0f) throw CommandException{"Duration must be positive."};

            uint32_t magnitude = 1;
            if (tokens.size() >= 5) magnitude = parseUInt(tokens[4], "magnitude");
            if (magnitude == 0) throw CommandException{"Magnitude must be at least 1."};

            uint32_t count = 1;
            if (tokens.size() >= 6) count = parseUInt(tokens[5], "count");
            if (count == 0) throw CommandException{"Count must be at least 1."};

            auto& inv_component = target.getComponent<InventoryComponent>();

            uint32_t given = 0;
            for (uint32_t i = 0; i < count; ++i)
            {
                ItemStack stack{Items::Magic_Bottle, 1};
                stack.instanceID = generateUUID();
                auto& data = getOrCreateInstance(*stack.instanceID);
                auto& bottle = data.ensure<MagicEffectItemComponent>();
                bottle.effect    = effect;
                bottle.duration  = duration;
                bottle.magnitude = magnitude;

                ItemStack leftover = inv_component.inventory.addStackWithLeftover(stack);
                if (!leftover.empty())
                {
                    // No empty slot — discard the instance we just created so
                    // itemInstances doesn't leak the orphaned UUID.
                    if (leftover.instanceID.has_value()) removeInstance(*leftover.instanceID);
                    break;
                }
                ++given;
            }
            inv_component.markModified(server.getTick());

            std::wostringstream msg;
            msg << L"Gave " << given << L"x Magic Bottle (" << effect_name
                << L", " << static_cast<int>(duration) << L"s, lvl " << magnitude
                << L") to " << utf8tow(target_nick);
            if (given < count) msg << L" (inventory full)";
            context.reply(msg.str());
        }
    }},

    {L"weather", {false, true, true,
        [](std::wstring command, CommandContext& context)
        {
            auto tokens = tokenize(command);
            requireArgs(tokens, 2, "Usage: /weather <clear|rain|thunder> [duration_seconds]");

            World& world = *context.world();

            const std::wstring& state_token = tokens[1];

            WeatherState new_state;
            if      (state_token == L"clear")   new_state = WeatherState::Clear;
            else if (state_token == L"rain")    new_state = WeatherState::Rain;
            else if (state_token == L"thunder") new_state = WeatherState::Thunder;
            else throw CommandException{"Usage: /weather <clear|rain|thunder> [duration_seconds]"};

            // Default duration: long enough to actually use the weather for
            // something, short enough that /weather doesn't silently freeze
            // the forecast for an hour.
            constexpr float DEFAULT_DURATION_SECONDS = 600.0f;

            float duration = DEFAULT_DURATION_SECONDS;
            if (tokens.size() >= 3)
            {
                duration = parseFloat(tokens[2], "duration_seconds");
                if (duration <= 0.0f) throw CommandException{"duration_seconds must be > 0."};
            }

            world.weather      = new_state;
            world.weatherTimer = duration;

            std::wostringstream msg;
            msg << L"Weather set to " << state_token << L" for " << duration << L"s.";
            context.reply(msg.str());
        }
    }},

    {L"time", {false, true, true,
        [](std::wstring command, CommandContext& context)
        {
            auto tokens = tokenize(command);
            requireArgs(tokens, 3, "Usage: /time set <0..1200>  |  /time add <seconds>");

            World& world = *context.world();

            const std::wstring& sub = tokens[1];
            float value = parseFloat(tokens[2], "value");

            if (sub == L"set")
            {
                if (value < 0.0f || value > World::DAY_CYCLE_DURATION)
                    throw CommandException{"Value for /time set must be in [0, 1200]."};

                world.dayTime = value;
            }
            else if (sub == L"add")
            {
                float next = world.dayTime + value;
                int64_t day_shift = 0;
                while (next >= World::DAY_CYCLE_DURATION) { next -= World::DAY_CYCLE_DURATION; day_shift++; }
                while (next < 0.0f)                        { next += World::DAY_CYCLE_DURATION; day_shift--; }

                world.dayTime = next;
                if (day_shift >= 0)
                    world.days += static_cast<uint64_t>(day_shift);
                else
                {
                    uint64_t back = static_cast<uint64_t>(-day_shift);
                    world.days = (back > world.days) ? 0 : world.days - back;
                }
            }
            else
            {
                throw CommandException{"Usage: /time set <value>  |  /time add <value>"};
            }

            std::wostringstream msg;
            msg << L"World time: day " << world.days << L", dayTime " << world.dayTime;
            context.reply(msg.str());
        }
    }},

    //
    // ---- Administrative commands ----
    //

    {L"tick", {false, false, true,
        [](std::wstring command, CommandContext& context)
        {
            auto tokens = tokenize(command);
            if (tokens.size() != 3 || tokens[1] != L"sprint")
                throw CommandException{"Usage: /tick sprint <count>"};

            uint32_t count = parseUInt(tokens[2], "count");
            if (count == 0 || count > 1000000)
                throw CommandException{"Tick sprint count must be between 1 and 1000000."};

            GameServer& server = requireServer(context);
            server.requestTickSprint(count);
            context.reply(L"Queued " + std::to_wstring(count) + L" extra server ticks.");
        }
    }},

    {L"op", {false, false, true,
        [](std::wstring command, CommandContext& context)
        {
            auto tokens = tokenize(command);
            requireArgs(tokens, 2, "Usage: /op <nickname>");

            GameServer& server = requireServer(context);
            std::string target = wtoutf8(tokens[1]);

            if (server.isOperator(target))
                throw CommandException{target + " is already an operator."};

            server.addOperator(target);

            std::cout << "[Server] " << actingNickname(context) << " granted operator to " << target << '\n';
            context.reply(L"Granted operator: " + tokens[1]);
        }
    }},

    {L"deop", {false, false, true,
        [](std::wstring command, CommandContext& context)
        {
            auto tokens = tokenize(command);
            requireArgs(tokens, 2, "Usage: /deop <nickname>");

            GameServer& server = requireServer(context);
            std::string target = wtoutf8(tokens[1]);

            if (!server.isOperator(target))
                throw CommandException{target + " is not an operator."};

            server.removeOperator(target);

            std::cout << "[Server] " << actingNickname(context) << " revoked operator from " << target << '\n';
            context.reply(L"Revoked operator: " + tokens[1]);
        }
    }},

    {L"kick", {false, false, true,
        [](std::wstring command, CommandContext& context)
        {
            auto tokens = tokenize(command);
            requireArgs(tokens, 2, "Usage: /kick <nickname> [reason]");

            GameServer& server = requireServer(context);
            std::string target = wtoutf8(tokens[1]);
            std::string reason = joinRest(tokens, 2);

            if (!server.kickClient(target, utf8tow(reason)))
                throw CommandException{"Player not online: " + target};

            std::cout << "[Server] " << actingNickname(context) << " kicked " << target;
            if (!reason.empty()) std::cout << ": " << reason;
            std::cout << '\n';

            context.reply(L"Kicked " + tokens[1]);
        }
    }},

    {L"ban", {false, false, true,
        [](std::wstring command, CommandContext& context)
        {
            auto tokens = tokenize(command);
            requireArgs(tokens, 2, "Usage: /ban <nickname> [reason]");

            GameServer& server = requireServer(context);
            std::string target = wtoutf8(tokens[1]);
            std::string reason = joinRest(tokens, 2);

            server.addBan(target, reason);
            // Not every banned player is currently connected; a persistent ban
            // only requires the banned.json entry. Kick if they happen to be
            // online right now.
            bool was_online = server.kickClient(target, utf8tow(reason.empty() ? std::string("banned") : reason));

            std::cout << "[Server] " << actingNickname(context) << " banned " << target;
            if (!reason.empty()) std::cout << ": " << reason;
            if (!was_online)     std::cout << " (offline)";
            std::cout << '\n';

            context.reply(L"Banned " + tokens[1]);
        }
    }},

    {L"unban", {false, false, true,
        [](std::wstring command, CommandContext& context)
        {
            auto tokens = tokenize(command);
            requireArgs(tokens, 2, "Usage: /unban <nickname>");

            GameServer& server = requireServer(context);
            std::string target = wtoutf8(tokens[1]);

            if (!server.removeBan(target))
                throw CommandException{target + " is not banned."};

            std::cout << "[Server] " << actingNickname(context) << " unbanned " << target << '\n';
            context.reply(L"Unbanned " + tokens[1]);
        }
    }},

    //
    // ---- Debug / operator-only tools (previously the lh_* set) ----
    //

    {L"entities", {false, true, true,
        [](std::wstring /*command*/, CommandContext& context)
        {
            World* world = context.world();
            context.reply(L"Entities:");

            for(auto& [uuid, entity] : world->getEntities())
            {
                std::string uuid_string = uuid.toString();
                context.reply(L"   " + utf8tow(uuid_string));
            }

            context.reply(L"Players:");
            for(UUID uuid : world->getPlayerEntityIDs())
            {
                auto& e = world->getEntity(uuid);

                std::string uuid_string = uuid.toString();
                std::string nickname = e.getComponent<PlayerControlledComponent>().identity.display_name;

                context.reply(L"   entity " + utf8tow(uuid_string) + L" (player " + utf8tow(nickname) + L")");
            }
        }
    }},

    {L"force-generate", {false, true, true,
        [](std::wstring command, CommandContext& context)
        {
            auto tokens = tokenize(command);
            requireArgs(tokens, 2, "Usage: /force-generate <chunk_position>");

            auto* world = dynamic_cast<ServerWorld*>(context.world());
            if (!world)
                throw CommandException{"This command can only be run on the server."};

            int chunk_position;
            try
            {
                size_t parsed = 0;
                long long value = std::stoll(tokens[1], &parsed);
                if (parsed != tokens[1].size()
                    || value < std::numeric_limits<int>::min()
                    || value > std::numeric_limits<int>::max())
                    throw std::out_of_range("chunk position");
                chunk_position = static_cast<int>(value);
            }
            catch (const std::exception&)
            {
                throw CommandException{"chunk_position must be a valid integer."};
            }

            world->loadOrCreateChunk(chunk_position);
            world->saveChunk(chunk_position);
            context.reply(L"Generated and saved chunk " + std::to_wstring(chunk_position), bb::Color::Green);
        }
    }},

    {L"add-velocity", {false, true, true,
        [](std::wstring command, CommandContext& context)
        {
            auto tokens = tokenize(command);
            requireArgs(tokens, 4, "Usage: /add-velocity <uuid> <x> <y>");

            World* world = context.world();

            std::string uuid_string = wtoutf8(tokens[1]);
            auto uuid_opt = uuidFromString(uuid_string);
            if (!uuid_opt.has_value()) throw CommandException{"Non valid UUID"};

            float x = parseFloat(tokens[2], "x");
            float y = parseFloat(tokens[3], "y");

            Entity& entity = world->getEntity(*uuid_opt);
            if (!entity.hasComponent<PhysicsComponent>())
                throw CommandException{"Entity has no PhysicsComponent."};

            entity.getComponent<PhysicsComponent>().velocity += bb::Vector2<double>(x, y);
            entity.getComponent<PhysicsComponent>().markModified(requireServer(context).getTick());
        }
    }},

    {L"spawn-ai", {false, true, true,
        [](std::wstring command, CommandContext& context)
        {
            auto tokens = tokenize(command);
            requireArgs(tokens, 3, "Usage: /spawn-ai <x> <y>");

            World* world = context.world();

            float x = parseFloat(tokens[1], "x");
            float y = parseFloat(tokens[2], "y");

            Entity entity(generateUUID());

            entity.addComponent(TransformComponent{{x, y}, {1.0f, 0.75f}, bb::degrees(0.0f)});
            entity.addComponent(PhysicsComponent{{0.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, 0.0f}, 1.0f, true, true, false, true});
            entity.addComponent(RenderComponent{ContentProfiles::textureFromName("blockbit:pig").value(), {{0, 0}, {16, 12}}, {1.0f, 0.75f}});
            entity.addComponent(HealthComponent{100, 100});

            AIComponent ai;
            ai.personality = AIComponent::Personality::Aggressive;
            ai.state       = AIComponent::State::Idle;
            entity.addComponent(ai);

            AnimationComponent animation;

            animation.animations =
            {
                {AnimationState::Idle, AnimationClip{0, 2, 0.5f, true}},
                {AnimationState::Walking, AnimationClip{2, 2, 0.5f, true}}
            };

            animation.frameSize = {16, 12};

            entity.addComponent(animation);

            world->addEntity(std::move(entity));
        }
    }},

    {L"spawn-cube", {false, true, true,
        [](std::wstring command, CommandContext& context)
        {
            auto tokens = tokenize(command);
            requireArgs(tokens, 3, "Usage: /spawn-cube <x> <y>");

            World* world = context.world();

            double x = parseFloat(tokens[1], "x");
            double y = parseFloat(tokens[2], "y");

            Entity entity = PrefabRegistry::get("blockbit:cube").cloneAs(generateUUID());

            auto& transform = entity.getComponent<TransformComponent>();
            transform.position          = {x, y};
            transform.previous_position = {x, y};
            transform.render_position   = {x, y};

            world->addEntity(std::move(entity));
        }
    }},

    {L"spawn-explosive", {false, true, true,
        [](std::wstring command, CommandContext& context)
        {
            auto tokens = tokenize(command);
            requireArgs(tokens, 5, "Usage: /spawn-explosive <x> <y> <force> <fuse>");

            World* world = context.world();

            float x     = parseFloat(tokens[1], "x");
            float y     = parseFloat(tokens[2], "y");
            float force = parseFloat(tokens[3], "force");
            float fuse  = parseFloat(tokens[4], "fuse");

            Entity entity(generateUUID());

            entity.addComponent(TransformComponent{{x, y}, {1.0f, 0.75f}, bb::degrees(0.0f)});
            entity.addComponent(PhysicsComponent{{0.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, 0.0f}, 1.0f, true, true, false, true});
            entity.addComponent(RenderComponent{ContentProfiles::textureFromName("blockbit:pig").value(), {{0, 0}, {16, 12}}, {1.0f, 0.75f}});
            entity.addComponent(HealthComponent{100, 100});

            ExplosiveComponent explosive;
            explosive.force = force;
            explosive.fuseTime = fuse;
            entity.addComponent(explosive);

            AnimationComponent animation;

            animation.animations =
            {
                {AnimationState::Idle, AnimationClip{0, 2, 0.5f, true}},
                {AnimationState::Walking, AnimationClip{2, 2, 0.5f, true}}
            };

            animation.frameSize = {16, 12};

            entity.addComponent(animation);

            world->addEntity(std::move(entity));
        }
    }},

    {L"noclip", {false, true, true,
        [](std::wstring command, CommandContext& context)
        {
            GameServer& server = requireServer(context);
            World& world = *context.world();

            auto tokens = tokenize(command);

            std::string target_nick;
            if (tokens.size() >= 2)
            {
                target_nick = wtoutf8(tokens[1]);

                if (!context.senderIsOperator() && target_nick != context.senderNickname())
                    throw CommandException{"Only operators can toggle noclip on other players."};
            }
            else
            {
                target_nick = context.senderNickname();
                if (target_nick.empty() || target_nick == "<console>")
                    throw CommandException{"Usage: /noclip <player>"};
            }

            auto entity_id = server.findEntityByNickname(target_nick);
            if (!entity_id.has_value())
                throw CommandException{"Player not online: " + target_nick};

            Entity& self = world.getEntity(*entity_id);
            if (!self.hasComponent<PlayerControlledComponent>() || !self.hasComponent<PhysicsComponent>())
                throw CommandException{"Target has no player/physics components."};

            auto& player = self.getComponent<PlayerControlledComponent>();
            auto& physics = self.getComponent<PhysicsComponent>();

            player.noclip = !player.noclip;
            player.jump = false;
            player.markModified(server.getTick());

            physics.isStatic = player.noclip;
            physics.isGravityActive = !player.noclip;
            physics.velocity = {0.0f, 0.0f};
            physics.force = {0.0f, 0.0f};
            physics.markModified(server.getTick());

            std::wstring state = player.noclip ? L"enabled" : L"disabled";
            context.reply(L"Noclip " + state + L" for " + utf8tow(target_nick));
        }
    }},

    {L"spawn-mannequin", {false, true, true,
        [](std::wstring command, CommandContext& context)
        {
            auto tokens = tokenize(command);
            requireArgs(tokens, 3, "Usage: /spawn-mannequin <x> <y>");

            World* world = context.world();

            float x = parseFloat(tokens[1], "x");
            float y = parseFloat(tokens[2], "y");

            Entity entity(generateUUID());

            entity.addComponent(TransformComponent{{x, y}, {0.75f, 1.0f}, bb::degrees(0.0f)});
            entity.addComponent(PhysicsComponent{{0.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, 0.0f}, 1.0f, true, true, false, true});

            InventoryComponent inv(36);
            inv.inventory.slots[0] = {Items::Dynamite, 16};
            inv.inventory.slots[1] = {Items::Bucket, 1};
            inv.inventory.slots[2] = {Items::Workbench, 64};
            inv.inventory.slots[3] = {Items::Lighter, 1};
            inv.inventory.slots[4] = {Items::Diamond_Pickaxe, 1};
            inv.inventory.slots[5] = {Items::Diamond_Axe, 1};
            inv.inventory.slots[6] = {Items::Diamond_Shovel, 1};
            entity.addComponent(std::move(inv));
            entity.addComponent(RenderComponent{ContentProfiles::textureFromName("blockbit:player").value(), {{0, 0}, {16, 16}}, {1.0f, 1.0f}});
            entity.addComponent(HealthComponent{100, 100});

            world->addEntity(std::move(entity));
        }
    }}
};

const Command& findCommand(const std::wstring& command_line)
{
    std::wistringstream stream(command_line);
    std::wstring command_name;
    stream >> command_name;

    const auto it = commandDatabase.find(command_name);
    if (it == commandDatabase.end())
        throw CommandException{"No command found: " + std::string(command_name.begin(), command_name.end())};
    return it->second;
}

void invokeCommand(const Command& command,
                   const std::wstring& command_line,
                   CommandContext& context)
{
    if (command.requires_game && context.game() == nullptr)
        throw CommandException{"That command is client-only."};
    if (command.requires_world && context.world() == nullptr)
        throw CommandException{"This command requires a loaded world."};
    if (command.requires_operator && !context.senderIsOperator())
        throw CommandException{"You are not an operator."};

    command.on_call(command_line, context);
}

void executeCommandLine(const std::wstring& command_line, CommandContext& context)
{
    invokeCommand(findCommand(command_line), command_line, context);
}
