// Dedicated/headless server entry point. Compiled only into BlockbitServer.
//
// Operates on a *server directory* (analogous to a Minecraft server folder):
//
//     <server_dir>/
//         config.json       - name/description/port/tick_rate/max_players/world
//         worlds/<name>/    - the active world's data
//         ops.json          - array of operator nicknames
//         banned.json       - array of {nickname, reason, banned_at}
//
// Usage:
//   BlockbitServer <server_dir>              - requires an existing config.json
//   BlockbitServer <server_dir> --init       - prompt-driven first-time setup
//
// In either case, control lands in the interactive management menu first;
// the server only starts when the operator types `start`.

#include "../include/GameServer.hpp"
#include "../include/TransportFactory.hpp"
#include "../include/Command.hpp"
#include "../include/World.hpp"
#include "../include/GameCommon.hpp"
#include "../include/Prefab.hpp"
#include "../include/EffectRegistry.hpp"
#include "../include/StructureRegistry.hpp"
#include "../include/GameRegistries.hpp"
#include "../include/PackManager.hpp"
#include "../include/ServerConfig.hpp"
#include "../include/ServerWorld.hpp"
#include "../include/Block.hpp"
#include "../include/Item.hpp"
#include "../include/ItemDataComponent.hpp"
#include "../include/FlatWorldGenerator.hpp"
#include "../include/GameRegistries.hpp"
#include "../include/ServerConsoleUI.hpp"
#include "../include/ServerConsoleModel.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <queue>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include <ftxui/component/component.hpp>
#include <ftxui/component/event.hpp>
#include <ftxui/component/screen_interactive.hpp>
#include <ftxui/dom/elements.hpp>

#ifdef _WIN32
    #include <io.h>
#else
    #include <unistd.h>
#endif

namespace
{
    // ---------- ANSI terminal helpers ----------
    //
    // Auto-disabled when stdout isn't a TTY (piped/redirected) or NO_COLOR is
    // set. All colour helpers are no-ops in that case so the output stays
    // greppable.

    bool g_use_ansi = false;

    void detectAnsiSupport()
    {
        if (std::getenv("NO_COLOR")) { g_use_ansi = false; return; }
    #ifdef _WIN32
        g_use_ansi = _isatty(_fileno(stdout)) != 0;
    #else
        g_use_ansi = isatty(fileno(stdout)) != 0;
    #endif
    }

    bool hasInteractiveTerminal()
    {
    #ifdef _WIN32
        return _isatty(_fileno(stdin)) != 0 && _isatty(_fileno(stdout)) != 0;
    #else
        return isatty(STDIN_FILENO) != 0 && isatty(STDOUT_FILENO) != 0;
    #endif
    }

    const char* ansi(const char* code) { return g_use_ansi ? code : ""; }

    namespace c
    {
        inline const char* reset()   { return ansi("\x1b[0m");  }
        inline const char* bold()    { return ansi("\x1b[1m");  }
        inline const char* dim()     { return ansi("\x1b[2m");  }
        inline const char* red()     { return ansi("\x1b[31m"); }
        inline const char* green()   { return ansi("\x1b[32m"); }
        inline const char* yellow()  { return ansi("\x1b[33m"); }
        [[maybe_unused]] inline const char* blue() { return ansi("\x1b[34m"); }
        inline const char* magenta() { return ansi("\x1b[35m"); }
        inline const char* cyan()    { return ansi("\x1b[36m"); }
        inline const char* gray()    { return ansi("\x1b[90m"); }
    }

    enum class LogLevel { Info, Success, Warning, Error };

    template <typename... Values>
    void logServer(LogLevel level, const Values&... values)
    {
        const char* label = "INFO";
        const char* color = c::cyan();
        std::ostream* output = &std::cout;

        switch (level)
        {
            case LogLevel::Success:
                label = "SUCCESS";
                color = c::green();
                break;
            case LogLevel::Warning:
                label = "WARN";
                color = c::yellow();
                break;
            case LogLevel::Error:
                label = "ERROR";
                color = c::red();
                output = &std::cerr;
                break;
            case LogLevel::Info:
                break;
        }

        *output << color << "[Server/" << label << "] ";
        (*output << ... << values);
        *output << c::reset() << '\n';
    }

    // Draws a two-line separator rule, e.g.
    //   ─────── TITLE ───────
    void printRule(const std::string& title = "")
    {
        const char* line = g_use_ansi ? "─" : "-";
        const int width = 60;

        if (title.empty())
        {
            for (int i = 0; i < width; ++i) std::cout << line;
            std::cout << '\n';
            return;
        }

        int pad = width - static_cast<int>(title.size()) - 2;
        if (pad < 2) pad = 2;
        int left = pad / 2;
        int right = pad - left;

        std::cout << c::gray();
        for (int i = 0; i < left; ++i) std::cout << line;
        std::cout << ' ' << c::bold() << c::cyan() << title << c::reset() << c::gray() << ' ';
        for (int i = 0; i < right; ++i) std::cout << line;
        std::cout << c::reset() << '\n';
    }

    // Length of a decorated string, ignoring any CSI ANSI escape sequences
    // (so the banner's right border lines up regardless of colouring).
    int visibleLength(const std::string& s)
    {
        int n = 0;
        for (size_t i = 0; i < s.size(); ++i)
        {
            if (s[i] == '\x1b' && i + 1 < s.size() && s[i + 1] == '[')
            {
                i += 2;
                while (i < s.size() && s[i] != 'm') ++i;
                continue;
            }
            ++n;
        }
        return n;
    }

    void printBanner(const std::filesystem::path& server_dir, const ServerConfig& cfg)
    {
        const char* tl = g_use_ansi ? "╭" : "+";
        const char* tr = g_use_ansi ? "╮" : "+";
        const char* bl = g_use_ansi ? "╰" : "+";
        const char* br = g_use_ansi ? "╯" : "+";
        const char* h  = g_use_ansi ? "─" : "-";
        const char* v  = g_use_ansi ? "│" : "|";

        const int width = std::max({
            60,
            visibleLength(server_dir.string()) + 4,
            visibleLength(cfg.server_name) + 4,
            visibleLength(cfg.server_description) + 4
        });

        auto hline = [&](const char* corner_l, const char* corner_r)
        {
            std::cout << c::cyan() << corner_l;
            for (int i = 0; i < width - 2; ++i) std::cout << h;
            std::cout << corner_r << c::reset() << '\n';
        };

        auto content = [&](const std::string& text)
        {
            std::cout << c::cyan() << v << c::reset() << ' ' << text;
            int visible = visibleLength(text);
            for (int i = visible; i < width - 4; ++i) std::cout << ' ';
            std::cout << ' ' << c::cyan() << v << c::reset() << '\n';
        };

        hline(tl, tr);
        content(std::string(c::bold()) + "BLOCKBIT DEDICATED SERVER" + c::reset());
        content(std::string(c::dim()) + "server dir: " + c::reset() + server_dir.string());
        content(std::string(c::dim()) + "name:       " + c::reset() + cfg.server_name);
        content(std::string(c::dim()) + "description:" + c::reset() + " " + cfg.server_description);
        content(std::string(c::dim()) + "world:      " + c::reset()
                + c::green() + (cfg.world_name.empty() ? "<none>" : cfg.world_name) + c::reset()
                + c::dim() + "  port=" + c::reset() + std::to_string(cfg.port)
                + c::dim() + "  tick=" + c::reset() + std::to_string(cfg.tick_rate) + c::dim() + "Hz" + c::reset()
                + c::dim() + "  max=" + c::reset() + std::to_string(cfg.max_players));
        hline(bl, br);
    }

    void printPrompt(const std::string& label = "menu")
    {
        const char* arrow = g_use_ansi ? "❯" : ">";
        std::cout << c::magenta() << '[' << label << "] " << c::bold() << c::cyan() << arrow << c::reset() << ' ' << std::flush;
    }

    // ---------- commands & global state ----------

    std::atomic_bool g_running{true};        // false = fully exit the program (SIGINT/SIGTERM)
    std::atomic_bool g_stop_requested{false}; // true = tear the server down, return to menu
    std::atomic_bool g_tui_active{false};

    void signalHandler(int /*signum*/)
    {
        g_running = false;
    }

    // Erase the current prompt line, print `text` (with a trailing newline), then
    // re-draw the server prompt. Use for any async output emitted during a tick
    // so the operator's prompt line stays coherent.
    void writeAsyncLine(const std::string& text)
    {
        if (g_use_ansi) std::cout << "\r\x1b[2K";
        else            std::cout << '\r';
        std::cout << text;
        if (text.empty() || text.back() != '\n') std::cout << '\n';
        if (!g_tui_active) printPrompt("server");
    }

    class StdoutCommandSink : public CommandContext
    {
    public:
        StdoutCommandSink(World* world, GameServer* server) : world_ptr(world), server_ptr(server) {}

        void reply(const std::wstring& line) override
        {
            std::cout << std::string(line.begin(), line.end()) << '\n';
        }

        void reply(const std::wstring& line, bb::Color /*color*/) override
        {
            std::cout << std::string(line.begin(), line.end()) << '\n';
        }

        World*      world()  override                { return world_ptr; }
        GameServer* server() override                { return server_ptr; }
        std::string senderNickname() const override  { return "<console>"; }
        bool        senderIsOperator() const override { return true; }

    private:
        World* world_ptr;
        GameServer* server_ptr;
    };

    struct CliArgs
    {
        std::filesystem::path server_dir;
        bool init = false;
        bool show_help = false;

        // Only used with --init; override whatever would otherwise be prompted.
        std::optional<std::string>   world_name;
        std::optional<uint32_t>      seed;
        std::optional<GenerationType> gen_type;
        std::optional<uint16_t>      port;
        std::optional<uint16_t>      tick_rate;
        std::optional<uint32_t>      max_players;
        std::optional<std::string>   server_name;
        std::optional<std::string>   server_description;
    };

    void printUsage()
    {
        std::cout <<
            "Blockbit dedicated server\n"
            "\n"
            "Usage:\n"
            "  BlockbitServer [server_dir]             Enter the management menu.\n"
            "  BlockbitServer [server_dir] --init      Create config.json via prompts, then\n"
            "                                         enter the management menu.\n"
            "  If server_dir is omitted, it will be requested interactively.\n"
            "\n"
            "The server directory holds config.json, worlds/, ops.json, banned.json.\n"
            "The server itself only starts once you type `start` in the menu.\n"
            "\n"
            "Flags (override prompts under --init; ignored otherwise):\n"
            "  --world-name <name>\n"
            "  --seed <n>\n"
            "  --flat | --normal | --dungeon-shooter | --skygrid | --randomizer | --noodle\n"
            "  --legacy\n"
            "  --port <n>             UDP listen port (default: " << GameServer::DEFAULT_PORT << ")\n"
            "  --tick-rate <n>        Server tick rate in Hz (default: 120)\n"
            "  --max-players <n>\n"
            "  --server-name <s>\n"
            "  --server-description <s>\n"
            "\n";
    }

    bool parseArgs(int argc, char* argv[], CliArgs& out)
    {
        bool got_server_dir = false;

        for (int i = 1; i < argc; i++)
        {
            std::string arg = argv[i];

            auto require = [&](const char* name) -> std::optional<std::string>
            {
                if (i + 1 >= argc)
                {
                    logServer(LogLevel::Error, "Missing value for ", name);
                    return std::nullopt;
                }
                return std::string(argv[++i]);
            };

            if (arg == "-h" || arg == "--help")                 { out.show_help = true; return true; }
            else if (arg == "--init")                           { out.init = true; }
            else if (arg == "--world-name")
            {
                auto v = require("--world-name"); if (!v) return false; out.world_name = *v;
            }
            else if (arg == "--seed")
            {
                auto v = require("--seed"); if (!v) return false;
                try { out.seed = static_cast<uint32_t>(std::stoul(*v)); }
                catch (...) { logServer(LogLevel::Error, "Bad --seed value"); return false; }
            }
            else if (arg == "--flat")                           { out.gen_type = GenerationType::Flat; }
            else if (arg == "--normal")                         { out.gen_type = GenerationType::Normal; }
            else if (arg == "--dungeon-shooter")                { out.gen_type = GenerationType::DungeonShooter; }
            else if (arg == "--skygrid")                        { out.gen_type = GenerationType::Skygrid; }
            else if (arg == "--randomizer")                     { out.gen_type = GenerationType::Randomizer; }
            else if (arg == "--noodle")                         { out.gen_type = GenerationType::Noodle; }
            else if (arg == "--legacy")                         { out.gen_type = GenerationType::Legacy; }
            else if (arg == "--port")
            {
                auto v = require("--port"); if (!v) return false;
                try { out.port = static_cast<uint16_t>(std::stoi(*v)); }
                catch (...) { logServer(LogLevel::Error, "Bad --port value"); return false; }
            }
            else if (arg == "--tick-rate")
            {
                auto v = require("--tick-rate"); if (!v) return false;
                try { out.tick_rate = static_cast<uint16_t>(std::stoi(*v)); }
                catch (...) { logServer(LogLevel::Error, "Bad --tick-rate value"); return false; }
            }
            else if (arg == "--max-players")
            {
                auto v = require("--max-players"); if (!v) return false;
                try { out.max_players = static_cast<uint32_t>(std::stoul(*v)); }
                catch (...) { logServer(LogLevel::Error, "Bad --max-players value"); return false; }
            }
            else if (arg == "--server-name")
            {
                auto v = require("--server-name"); if (!v) return false; out.server_name = *v;
            }
            else if (arg == "--server-description")
            {
                auto v = require("--server-description"); if (!v) return false; out.server_description = *v;
            }
            else if (!got_server_dir && !arg.empty() && arg[0] != '-')
            {
                out.server_dir = arg;
                got_server_dir = true;
            }
            else
            {
                logServer(LogLevel::Error, "Unknown argument: ", arg);
                return false;
            }
        }

        return true;
    }

    GenerationProperties defaultGenerationProperties(GenerationType type)
    {
        GenerationProperties p;
        p.type         = type;
        p.base_height  = 55.0f;
        p.height_scale = 35.0f;
        p.frequency    = 0.035f;
        p.amplitude    = 1.0f;
        p.persistence  = 0.55f;
        return p;
    }

    const char* generationTypeLabel(GenerationType t)
    {
        switch (t)
        {
            case GenerationType::Flat:           return "flat";
            case GenerationType::DungeonShooter: return "dungeon_shooter";
            case GenerationType::Skygrid:        return "skygrid";
            case GenerationType::Randomizer:     return "randomizer";
            case GenerationType::Noodle:         return "noodle";
            case GenerationType::Legacy:         return "legacy";
            case GenerationType::Normal:
            default:                             return "normal";
        }
    }

    // Background thread drains stdin into a queue so both the blocking menu
    // prompts and the server-loop non-blocking checks share one reader. This
    // sidesteps poll()/read() which don't exist on Windows; std::getline is
    // the only truly portable stdin primitive.
    class StdinQueue
    {
        std::mutex m;
        std::condition_variable cv;
        std::queue<std::string> lines;
        bool eof = false;
        bool read_requested = false;
    public:
        StdinQueue()
        {
            std::thread([this]
            {
                while (true)
                {
                    {
                        std::unique_lock<std::mutex> lock(m);
                        cv.wait(lock, [this]{ return read_requested || eof; });
                        if (eof) return;
                        read_requested = false;
                    }

                    std::string line;
                    if (!std::getline(std::cin, line))
                    {
                        std::lock_guard<std::mutex> lock(m);
                        eof = true;
                        cv.notify_all();
                        return;
                    }

                    {
                        std::lock_guard<std::mutex> lock(m);
                        lines.push(std::move(line));
                    }
                    cv.notify_all();
                }
            }).detach();
        }

        std::optional<std::string> tryGet()
        {
            std::lock_guard<std::mutex> lock(m);
            if (lines.empty())
            {
                if (!eof)
                {
                    read_requested = true;
                    cv.notify_all();
                }
                return std::nullopt;
            }
            std::string line = std::move(lines.front());
            lines.pop();
            return line;
        }

        std::optional<std::string> get()
        {
            std::unique_lock<std::mutex> lock(m);
            if (lines.empty() && !eof)
            {
                read_requested = true;
                cv.notify_all();
            }
            cv.wait(lock, [this]{ return !lines.empty() || eof; });
            if (lines.empty()) return std::nullopt;
            std::string line = std::move(lines.front());
            lines.pop();
            return line;
        }
    };

    StdinQueue& stdinQueue()
    {
        // The reader is detached and may still be blocked in getline when main
        // returns. Keep its queue alive until process termination.
        static StdinQueue* q = new StdinQueue();
        return *q;
    }

    std::optional<std::string> tryReadStdinLine()
    {
        return stdinQueue().tryGet();
    }

    std::optional<std::filesystem::path> promptServerDirectory()
    {
        if (hasInteractiveTerminal())
        {
            std::string path_text;
            std::string error_text;
            std::filesystem::path result;
            bool accepted = false;
            auto screen = ftxui::ScreenInteractive::Fullscreen();
            ftxui::InputOption input_options;
            input_options.multiline = false;
            auto path_input = ftxui::Input(&path_text, "server directory", input_options);
            auto submit = [&]
            {
                const auto first = path_text.find_first_not_of(" \t\r\n");
                if (first == std::string::npos)
                {
                    error_text = "Enter a server directory.";
                    return;
                }
                const auto last = path_text.find_last_not_of(" \t\r\n");
                result = path_text.substr(first, last - first + 1);
                accepted = true;
                screen.Exit();
            };
            auto submit_button = ftxui::Button("Continue", submit);
            auto cancel_button = ftxui::Button("Cancel", [&] { screen.Exit(); });
            auto buttons = ftxui::Container::Horizontal({submit_button, cancel_button});
            auto controls = ftxui::Container::Vertical({path_input, buttons});
            auto renderer = ftxui::Renderer(controls, [&]
            {
                return ftxui::vbox({
                    ftxui::text("BLOCKBIT DEDICATED SERVER") | ftxui::bold | ftxui::color(ftxui::Color::Cyan),
                    ftxui::text("Choose a directory for this server."),
                    ftxui::text("Server directory"),
                    path_input->Render() | ftxui::border,
                    ftxui::text(error_text) | ftxui::color(ftxui::Color::Red),
                    ftxui::hbox({submit_button->Render(), ftxui::text("  "), cancel_button->Render()}),
                    ftxui::text("Enter to continue, Esc to cancel.") | ftxui::color(ftxui::Color::GrayLight)
                }) | ftxui::center;
            });
            auto component = ftxui::CatchEvent(renderer, [&](ftxui::Event event)
            {
                if (event == ftxui::Event::Return)
                {
                    submit();
                    return true;
                }
                if (event == ftxui::Event::Escape)
                {
                    screen.Exit();
                    return true;
                }
                return false;
            });
            screen.Loop(component);
            if (accepted) return result;
            return std::nullopt;
        }

        while (true)
        {
            std::cout << c::cyan() << "Server directory" << c::reset()
                      << c::gray() << " (path): " << c::reset() << std::flush;

            auto input = stdinQueue().get();
            if (!input)
            {
                logServer(LogLevel::Error, "No server directory provided; standard input is closed.");
                return std::nullopt;
            }

            const auto first = input->find_first_not_of(" \t\r\n");
            if (first == std::string::npos)
            {
                logServer(LogLevel::Warning, "Server directory cannot be empty. Please enter a path.");
                continue;
            }

            const auto last = input->find_last_not_of(" \t\r\n");
            return std::filesystem::path(input->substr(first, last - first + 1));
        }
    }

    bool configureNewServerFTXUI(const CliArgs& args, ServerConfig& config)
    {
        std::string server_name = args.server_name.value_or(config.server_name);
        std::string description = args.server_description.value_or(config.server_description);
        std::string max_players = std::to_string(args.max_players.value_or(config.max_players));
        std::string port = std::to_string(args.port.value_or(config.port));
        std::string tick_rate = std::to_string(args.tick_rate.value_or(config.tick_rate));
        std::string error_text;
        bool accepted = false;
        auto screen = ftxui::ScreenInteractive::Fullscreen();

        ftxui::InputOption input_options;
        input_options.multiline = false;
        auto name_input = ftxui::Input(&server_name, "server name", input_options);
        auto description_input = ftxui::Input(&description, "description", input_options);
        auto players_input = ftxui::Input(&max_players, "20", input_options);
        auto port_input = ftxui::Input(&port, "34500", input_options);
        auto tick_input = ftxui::Input(&tick_rate, "120", input_options);

        auto submit = [&]
        {
            const auto trim = [](const std::string& value)
            {
                const auto first = value.find_first_not_of(" \t\r\n");
                if (first == std::string::npos) return std::string{};
                const auto last = value.find_last_not_of(" \t\r\n");
                return value.substr(first, last - first + 1);
            };
            auto parse_unsigned = [&](const std::string& text,
                                      uint64_t max,
                                      const char* label,
                                      uint64_t& value)
            {
                try
                {
                    const std::string trimmed = trim(text);
                    std::size_t parsed = 0;
                    const uint64_t number = std::stoull(trimmed, &parsed);
                    if (parsed != trimmed.size() || number == 0 || number > max)
                        throw std::invalid_argument("out of range");
                    value = number;
                    return true;
                }
                catch (const std::exception&)
                {
                    error_text = std::string("Invalid ") + label + ".";
                    return false;
                }
            };

            if (trim(server_name).empty())
            {
                error_text = "Server name is required.";
                return;
            }

            uint64_t parsed_players = 0;
            uint64_t parsed_port = 0;
            uint64_t parsed_tick_rate = 0;
            if (!parse_unsigned(max_players, std::numeric_limits<uint32_t>::max(),
                                "max players", parsed_players)
                || !parse_unsigned(port, std::numeric_limits<uint16_t>::max(),
                                   "port", parsed_port)
                || !parse_unsigned(tick_rate, std::numeric_limits<uint16_t>::max(),
                                   "tick rate", parsed_tick_rate))
                return;

            config.server_name = trim(server_name);
            config.server_description = description;
            config.max_players = static_cast<uint32_t>(parsed_players);
            config.port = static_cast<uint16_t>(parsed_port);
            config.tick_rate = static_cast<uint16_t>(parsed_tick_rate);
            accepted = true;
            screen.Exit();
        };
        auto save_button = ftxui::Button("Save server profile", submit);
        auto cancel_button = ftxui::Button("Cancel", [&] { screen.Exit(); });
        auto buttons = ftxui::Container::Horizontal({save_button, cancel_button});
        auto controls = ftxui::Container::Vertical({
            name_input, description_input, players_input, port_input, tick_input, buttons
        });
        auto renderer = ftxui::Renderer(controls, [&]
        {
            return ftxui::vbox({
                ftxui::text("NEW SERVER PROFILE") | ftxui::bold | ftxui::color(ftxui::Color::Cyan),
                ftxui::text("Configure the server before choosing a world."),
                ftxui::text("Server name"),
                name_input->Render() | ftxui::border,
                ftxui::text("Description"),
                description_input->Render() | ftxui::border,
                ftxui::hbox({
                    ftxui::vbox({ftxui::text("Max players"), players_input->Render() | ftxui::border}),
                    ftxui::vbox({ftxui::text("Port"), port_input->Render() | ftxui::border}),
                    ftxui::vbox({ftxui::text("Tick rate (Hz)"), tick_input->Render() | ftxui::border})
                }),
                ftxui::text(error_text) | ftxui::color(ftxui::Color::Red),
                ftxui::hbox({save_button->Render(), ftxui::text("  "), cancel_button->Render()}),
                ftxui::text("Tab/Shift+Tab to move, Enter to save, Esc to cancel.")
                    | ftxui::color(ftxui::Color::GrayLight)
            }) | ftxui::center;
        });
        auto component = ftxui::CatchEvent(renderer, [&](ftxui::Event event)
        {
            if (event == ftxui::Event::Return)
            {
                submit();
                return true;
            }
            if (event == ftxui::Event::Escape)
            {
                screen.Exit();
                return true;
            }
            return false;
        });
        screen.Loop(component);
        return accepted;
    }

    // Reads a prompted line from stdin. Writes the prompt (with optional default
    // hint) to stdout coloured as a label. On EOF returns the default value.
    std::string promptLine(const std::string& prompt, const std::string& default_value)
    {
        std::cout << c::cyan() << "  " << prompt << c::reset();
        if (!default_value.empty())
        {
            std::cout << ' ' << c::dim() << "[" << default_value << "]" << c::reset();
        }
        std::cout << c::gray() << ": " << c::reset() << std::flush;

        auto maybe = stdinQueue().get();
        if (!maybe || maybe->empty()) return default_value;
        return std::move(*maybe);
    }

    // Numbered menu picker; returns the chosen index or defaults_idx on empty.
    int promptChoice(const std::string& prompt,
                     const std::vector<std::string>& options,
                     int default_idx)
    {
        std::cout << c::cyan() << "  " << prompt << c::reset() << '\n';
        for (size_t i = 0; i < options.size(); ++i)
        {
            bool is_default = (static_cast<int>(i) == default_idx);
            std::cout << "    " << c::yellow() << '[' << (i + 1) << "]" << c::reset()
                      << ' ' << options[i];
            if (is_default) std::cout << ' ' << c::dim() << "(default)" << c::reset();
            std::cout << '\n';
        }
        std::cout << c::gray() << "  pick 1-" << options.size()
                  << " [" << (default_idx + 1) << "]: " << c::reset() << std::flush;

        auto maybe_pick = stdinQueue().get();
        if (!maybe_pick || maybe_pick->empty()) return default_idx;
        std::string line = std::move(*maybe_pick);

        try
        {
            int v = std::stoi(line);
            if (v >= 1 && v <= static_cast<int>(options.size())) return v - 1;
        }
        catch (...) {}

        std::cout << c::yellow() << "  invalid choice, using default" << c::reset() << '\n';
        return default_idx;
    }

    bool promptYesNo(const std::string& prompt, bool default_yes)
    {
        std::string def = default_yes ? "Y/n" : "y/N";
        std::string ans = promptLine(prompt, def);
        if (ans.empty()) return default_yes;
        char c0 = static_cast<char>(std::tolower(static_cast<unsigned char>(ans[0])));
        if (c0 == 'y') return true;
        if (c0 == 'n') return false;
        return default_yes;
    }

    // ---------- --init walk-through ----------

    bool initializeServerDir(const CliArgs& args, ServerConfig& config)
    {
        try
        {
            std::filesystem::create_directories(args.server_dir / "worlds");
        }
        catch (const std::exception& e)
        {
            logServer(LogLevel::Error, "Could not create ", args.server_dir, ": ", e.what());
            return false;
        }

        if (hasInteractiveTerminal())
        {
            if (!configureNewServerFTXUI(args, config)) return false;
        }
        else
        {
            printRule("INIT");
            std::cout << c::dim() << "  Setting up a new server in " << args.server_dir << c::reset() << "\n\n";

            config.server_name = args.server_name
                ? *args.server_name : promptLine("Server name", config.server_name);
            config.server_description = args.server_description
                ? *args.server_description : promptLine("Server description", config.server_description);
            config.max_players = args.max_players
                ? *args.max_players
                : static_cast<uint32_t>(std::stoul(promptLine("Max players", std::to_string(config.max_players))));
            config.port = args.port
                ? *args.port
                : static_cast<uint16_t>(std::stoi(promptLine("Port", std::to_string(config.port))));
            config.tick_rate = args.tick_rate
                ? *args.tick_rate
                : static_cast<uint16_t>(std::stoi(promptLine("Tick rate (Hz)", std::to_string(config.tick_rate))));
        }

        if (args.world_name.has_value()) config.world_name = *args.world_name;
        if (args.seed.has_value()) config.seed = *args.seed;
        if (args.gen_type.has_value())
        {
            config.generation = defaultGenerationProperties(*args.gen_type);
        }

        // Seed empty ops.json / banned.json so operators see the files on day one.
        try
        {
            auto ops_path = args.server_dir / "ops.json";
            auto bans_path = args.server_dir / "banned.json";

            if (!std::filesystem::exists(ops_path))
            {
                std::ofstream out(ops_path);
                out << "[]";
            }
            if (!std::filesystem::exists(bans_path))
            {
                std::ofstream out(bans_path);
                out << "[]";
            }
        }
        catch (const std::exception& e)
        {
            logServer(LogLevel::Warning, "Could not seed ops/bans files: ", e.what());
        }

        saveServerConfig(args.server_dir, config);
        if (!hasInteractiveTerminal())
            logServer(LogLevel::Success, "Wrote ", args.server_dir / "config.json");
        return true;
    }

    // ---------- management menu ----------

    struct MenuContext
    {
        std::filesystem::path server_dir;
        ServerConfig config;
    };

    std::vector<std::string> listWorldDirs(const std::filesystem::path& server_dir)
    {
        std::vector<std::string> out;
        auto worlds_dir = server_dir / "worlds";

        std::error_code ec;
        if (!std::filesystem::exists(worlds_dir, ec)) return out;

        for (const auto& entry : std::filesystem::directory_iterator(worlds_dir, ec))
        {
            if (entry.is_directory(ec)) out.push_back(entry.path().filename().string());
        }
        std::sort(out.begin(), out.end());
        return out;
    }

    void cmdHelp()
    {
        printRule("COMMANDS");
        auto row = [](const char* name, const char* desc)
        {
            std::cout << "  " << c::yellow() << name << c::reset();
            int pad = 22 - static_cast<int>(std::strlen(name));
            for (int i = 0; i < pad; ++i) std::cout << ' ';
            std::cout << c::dim() << desc << c::reset() << '\n';
        };
        row("worlds | list",       "list worlds in this server dir");
        row("create",              "create a new world (interactive wizard)");
        row("select <name|idx>",   "set the active world");
        row("config",              "show the current config");
        row("set <key> <value>",   "edit port, tick-rate, max-players, max-ticks,");
        row("",                    "server-name, server-description, notify-player-join, tags");
        row("start",               "boot the server with the active world");
        row("1-5 | 0",             "menu shortcuts (0 quits)");
        row("help | ?",            "show this help");
        row("exit | quit",         "quit without starting");
    }

    void printMenuOptions()
    {
        printRule("SERVER MENU");
        std::cout << "  " << c::yellow() << "[1]" << c::reset() << " start server"
                  << "    " << c::yellow() << "[2]" << c::reset() << " create world"
                  << "    " << c::yellow() << "[3]" << c::reset() << " list worlds\n"
                  << "  " << c::yellow() << "[4]" << c::reset() << " server profile"
                  << "  " << c::yellow() << "[5]" << c::reset() << " help"
                  << "          " << c::yellow() << "[0]" << c::reset() << " quit\n"
                  << "  " << c::dim()
                  << "Commands: select <name|idx>, set <key> <value>, worlds, config, help, quit"
                  << c::reset() << '\n';
    }

    void cmdWorlds(const MenuContext& ctx)
    {
        auto worlds = listWorldDirs(ctx.server_dir);
        printRule("WORLDS");

        if (worlds.empty())
        {
            std::cout << "  " << c::dim() << "(no worlds yet — use `create`)" << c::reset() << '\n';
            return;
        }

        for (size_t i = 0; i < worlds.size(); ++i)
        {
            bool active = (worlds[i] == ctx.config.world_name);
            std::cout << "  " << c::yellow() << '[' << (i + 1) << "]" << c::reset()
                      << ' ' << (active ? c::green() : "") << worlds[i] << c::reset();
            if (active) std::cout << ' ' << c::green() << "(active)" << c::reset();
            std::cout << '\n';
        }
    }

    void cmdConfig(const MenuContext& ctx)
    {
        const auto& c_ = ctx.config;
        printRule("CONFIG");
        auto row = [](const char* key, const std::string& val)
        {
            std::cout << "  " << c::dim() << key << c::reset();
            int pad = 22 - static_cast<int>(std::strlen(key));
            for (int i = 0; i < pad; ++i) std::cout << ' ';
            std::cout << val << '\n';
        };
        row("server_name",        c_.server_name);
        row("server_description", c_.server_description);
        row("port",               std::to_string(c_.port));
        row("tick_rate",          std::to_string(c_.tick_rate) + " Hz");
        row("max_players",        std::to_string(c_.max_players));
        row("max_ticks_per_frame", std::to_string(c_.max_ticks_per_frame));
        row("notify_player_join", c_.notify_player_join ? "true" : "false");
        std::ostringstream tags;
        for (std::size_t i = 0; i < c_.tags.size(); ++i)
        {
            if (i != 0) tags << ", ";
            tags << c_.tags[i];
        }
        row("tags", tags.str().empty() ? "<none>" : tags.str());
        row("world_name",         c_.world_name.empty() ? "<none>" : c_.world_name);

        if (c_.generation.has_value())
        {
            row("generation.type",   generationTypeLabel(c_.generation->type));
        }
    }

    bool cmdSet(MenuContext& ctx, std::istringstream& args)
    {
        std::string key, value;
        args >> key;
        std::getline(args, value);
        // trim leading whitespace from value
        while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front()))) value.erase(value.begin());

        if (key.empty() || value.empty())
        {
            std::cout << c::yellow() << "  usage: set <key> <value>" << c::reset() << '\n';
            return false;
        }

        try
        {
            if      (key == "port")               ctx.config.port        = static_cast<uint16_t>(std::stoi(value));
            else if (key == "tick-rate" ||
                     key == "tick_rate")          ctx.config.tick_rate   = static_cast<uint16_t>(std::stoi(value));
            else if (key == "max-players" ||
                     key == "max_players")        ctx.config.max_players = static_cast<uint32_t>(std::stoul(value));
            else if (key == "max-ticks-per-frame" ||
                     key == "max_ticks_per_frame")
            {
                const auto parsed = std::stoull(value);
                if (parsed == 0 || parsed > std::numeric_limits<uint32_t>::max())
                    throw std::out_of_range("expected a value from 1 to 4294967295");
                ctx.config.max_ticks_per_frame = static_cast<uint32_t>(parsed);
            }
            else if (key == "server-name" ||
                     key == "server_name")        ctx.config.server_name = value;
            else if (key == "server-description"
                 ||  key == "server_description") ctx.config.server_description = value;
            else if (key == "tags")
            {
                ctx.config.tags.clear();
                std::istringstream tag_values(value);
                std::string tag;
                while (std::getline(tag_values, tag, ','))
                {
                    const auto first = tag.find_first_not_of(" \t\r\n");
                    if (first == std::string::npos) continue;
                    const auto last = tag.find_last_not_of(" \t\r\n");
                    ctx.config.tags.push_back(tag.substr(first, last - first + 1));
                }
            }
            else if (key == "notify-player-join" ||
                     key == "notify_player_join")
            {
                if (value == "true" || value == "1") ctx.config.notify_player_join = true;
                else if (value == "false" || value == "0") ctx.config.notify_player_join = false;
                else throw std::invalid_argument("expected true or false");
            }
            else
            {
                std::cout << c::yellow() << "  unknown key: " << key << c::reset() << '\n';
                return false;
            }
        }
        catch (const std::exception& e)
        {
            std::cout << c::red() << "  bad value: " << e.what() << c::reset() << '\n';
            return false;
        }

        saveServerConfig(ctx.server_dir, ctx.config);
        std::cout << c::green() << "  updated " << key << " -> " << value << c::reset() << '\n';
        return true;
    }

    bool cmdSelect(MenuContext& ctx, std::istringstream& args)
    {
        std::string arg;
        args >> arg;
        if (arg.empty())
        {
            std::cout << c::yellow() << "  usage: select <name|idx>" << c::reset() << '\n';
            return false;
        }

        auto worlds = listWorldDirs(ctx.server_dir);
        std::string chosen;

        // try index
        try
        {
            int idx = std::stoi(arg);
            if (idx >= 1 && idx <= static_cast<int>(worlds.size()))
            {
                chosen = worlds[idx - 1];
            }
        }
        catch (...) {}

        if (chosen.empty())
        {
            for (const auto& w : worlds)
            {
                if (w == arg) { chosen = w; break; }
            }
        }

        if (chosen.empty())
        {
            std::cout << c::red() << "  no world matches `" << arg << "`" << c::reset() << '\n';
            return false;
        }

        ctx.config.world_name = chosen;
        saveServerConfig(ctx.server_dir, ctx.config);
        std::cout << c::green() << "  active world -> " << chosen << c::reset() << '\n';
        return true;
    }

    // ---------- create-world wizard ----------
    //
    // Mirrors the GUI CreateWorldState: pick a name & seed, pick normal/flat/DS,
    // then collect the mode-specific parameters.

    void runFlatLayerEditor(std::vector<FlatWorldLayer>& layers)
    {
        std::vector<BlockKey> options;
        for (const auto& entry : gameRegistries().blocks.all())
            if (!entry.key.empty()) options.push_back(entry.key);
        std::sort(options.begin(), options.end());

        auto printLayers = [&]()
        {
            std::cout << c::dim() << "  layers (top first):" << c::reset() << '\n';
            if (layers.empty())
            {
                std::cout << "    " << c::dim() << "(none)" << c::reset() << '\n';
                return;
            }
            for (size_t i = layers.size(); i > 0; --i)
            {
                const auto& layer = layers[i - 1];
                std::cout << "    " << c::yellow() << '[' << (layers.size() - i + 1) << "]" << c::reset()
                          << ' ' << layer.block
                          << c::dim() << " x " << c::reset() << layer.count << '\n';
            }
        };

        while (true)
        {
            printLayers();
            std::string cmd = promptLine("flat> add | del <idx> | up/down <idx> | clear | reset | done", "done");
            std::istringstream parts(cmd);
            std::string verb; parts >> verb;

            if (verb == "done" || verb.empty()) break;
            if (verb == "reset")
            {
                layers = FlatWorldProperties::defaults().layers;
                continue;
            }
            if (verb == "clear")
            {
                layers.clear();
                continue;
            }
            if (verb == "del")
            {
                int idx = 0; parts >> idx;
                if (idx >= 1 && idx <= static_cast<int>(layers.size()))
                {
                    layers.erase(layers.begin() + (static_cast<int>(layers.size()) - idx));
                }
                continue;
            }
            if (verb == "up" || verb == "down")
            {
                int idx = 0; parts >> idx;
                const int size = static_cast<int>(layers.size());
                if (idx >= 1 && idx <= size
                    && ((verb == "up" && idx > 1) || (verb == "down" && idx < size)))
                {
                    const int layer_index = size - idx;
                    const int swap_index = verb == "up" ? layer_index + 1 : layer_index - 1;
                    std::swap(layers[layer_index], layers[swap_index]);
                }
                continue;
            }
            if (verb == "add")
            {
                if (options.empty())
                {
                    std::cout << c::yellow() << "  no registered blocks are available" << c::reset() << '\n';
                    continue;
                }
                const auto stone = std::find(options.begin(), options.end(), Blocks::Stone);
                const int default_pick = stone == options.end()
                    ? 0 : static_cast<int>(stone - options.begin());
                int pick = promptChoice("block", options, default_pick);
                int count = 1;
                try { count = std::stoi(promptLine("count", "1")); }
                catch (...) { count = 1; }
                if (count < 1) count = 1;
                if (count > CHUNK_HEIGHT) count = CHUNK_HEIGHT;
                layers.push_back({options[pick], count});
                continue;
            }

            std::cout << c::yellow() << "  unknown: " << verb << c::reset() << '\n';
        }
    }

    std::vector<std::string> selectWorldPacks()
    {
        std::vector<std::string> selected;
        const auto& packs = gameRegistries().loaded_packs;
        if (packs.empty()) return selected;

        printRule("CONTENT PACKS");
        std::cout << c::dim() << "  Choose which installed packs this world requires."
                  << c::reset() << '\n';
        for (const auto& pack : packs)
        {
            const bool required = pack.id == "blockbit";
            std::cout << "  " << pack.id << " v" << pack.version;
            if (required) std::cout << c::dim() << " (required)" << c::reset();
            std::cout << '\n';
            const std::string prompt = "include " + pack.id + " v" + pack.version + "?";
            if (required || promptYesNo(prompt, true))
                selected.push_back(pack.id);
        }
        return selected;
    }

    bool writeWorldPackManifest(const std::filesystem::path& world_path,
                                const std::vector<std::string>& selected_packs,
                                std::string& error)
    {
        nlohmann::json manifest = nlohmann::json::array();
        for (const auto& pack : gameRegistries().loaded_packs)
        {
            if (std::find(selected_packs.begin(), selected_packs.end(), pack.id) == selected_packs.end())
                continue;
            manifest.push_back({
                {"id", pack.id},
                {"version", pack.version},
                {"hash", pack.hash}
            });
        }

        std::ofstream out(world_path / "packs.json");
        if (!out)
        {
            error = "cannot write " + (world_path / "packs.json").string();
            return false;
        }
        out << manifest.dump(4) << '\n';
        if (!out)
        {
            error = "failed writing " + (world_path / "packs.json").string();
            return false;
        }
        return true;
    }

    bool runCreateWorldWizardFTXUI(MenuContext& ctx)
    {
        struct PackChoice
        {
            std::string id;
            std::string version;
            bool selected = true;
            bool required = false;
        };

        struct WorldSetup
        {
            std::string name;
            uint32_t seed = 0;
            GenerationProperties generation;
            std::vector<std::string> packs;
            bool make_active = true;
        };

        static const std::vector<std::string> generation_options{
            "Normal", "Flat", "Dungeon Shooter", "Skygrid", "Randomizer", "Noodle", "Legacy"
        };
        int generation_index = 0;
        std::string name;
        std::string seed_text;
        std::string base_height = "55";
        std::string height_scale = "35";
        std::string frequency = "0.035";
        std::string amplitude = "1";
        std::string persistence = "0.55";
        std::string noodle_threshold = "0.55";
        std::string flat_layers_text;
        std::string error_text;
        bool spawn_chest = false;
        bool make_active = true;
        bool accepted = false;
        auto screen = ftxui::ScreenInteractive::Fullscreen();

        const auto default_flat_layers = FlatWorldProperties::defaults().layers;
        for (const auto& layer : default_flat_layers)
        {
            if (!flat_layers_text.empty()) flat_layers_text += ',';
            flat_layers_text += layer.block + "=" + std::to_string(layer.count);
        }

        std::vector<PackChoice> pack_choices;
        const auto& loaded_packs = gameRegistries().loaded_packs;
        pack_choices.reserve(loaded_packs.size());
        for (const auto& pack : loaded_packs)
        {
            pack_choices.push_back({
                pack.id,
                pack.version,
                true,
                pack.id == "blockbit"
            });
        }

        ftxui::InputOption input_options;
        input_options.multiline = false;

        auto name_input = ftxui::Input(&name, "world name", input_options);
        auto seed_input = ftxui::Input(&seed_text, "blank = random", input_options);
        auto generation_input = ftxui::Radiobox(&generation_options, &generation_index);
        auto base_height_input = ftxui::Input(&base_height, input_options);
        auto height_scale_input = ftxui::Input(&height_scale, input_options);
        auto frequency_input = ftxui::Input(&frequency, input_options);
        auto amplitude_input = ftxui::Input(&amplitude, input_options);
        auto persistence_input = ftxui::Input(&persistence, input_options);
        auto noodle_threshold_input = ftxui::Input(&noodle_threshold, input_options);
        auto flat_layers_input = ftxui::Input(&flat_layers_text, input_options);
        auto spawn_chest_input = ftxui::Checkbox("Spawn item chest column at (0, surface)", &spawn_chest);
        auto make_active_input = ftxui::Checkbox("Set as active world after creation", &make_active);

        ftxui::Components pack_checkboxes;
        for (auto& pack : pack_choices)
        {
            if (pack.required) continue;
            std::string label = pack.id + " v" + pack.version;
            pack_checkboxes.push_back(ftxui::Checkbox(label, &pack.selected));
        }
        auto packs_container = ftxui::Container::Vertical(pack_checkboxes);
        auto packs_renderer = ftxui::Renderer(packs_container, [&]
        {
            ftxui::Elements entries;
            if (pack_choices.empty())
                entries.push_back(ftxui::text("No content packs installed"));
            else
            {
                std::size_t checkbox_index = 0;
                for (const auto& pack : pack_choices)
                {
                    if (pack.required)
                    {
                        entries.push_back(ftxui::text(pack.id + " v" + pack.version + " (required)")
                                              | ftxui::color(ftxui::Color::Green));
                    }
                    else
                    {
                        entries.push_back(pack_checkboxes[checkbox_index++]->Render());
                    }
                }
            }
            return ftxui::vbox(std::move(entries)) | ftxui::frame;
        });

        auto shared_generation_fields = ftxui::Container::Vertical({
            base_height_input,
            height_scale_input,
            frequency_input,
            amplitude_input,
            persistence_input
        });
        auto shared_generation_renderer = ftxui::Renderer(shared_generation_fields, [&]
        {
            return ftxui::vbox({
                ftxui::text("Base height") | ftxui::color(ftxui::Color::GrayLight),
                base_height_input->Render(),
                ftxui::text("Height scale") | ftxui::color(ftxui::Color::GrayLight),
                height_scale_input->Render(),
                ftxui::text("Frequency") | ftxui::color(ftxui::Color::GrayLight),
                frequency_input->Render(),
                ftxui::text("Amplitude") | ftxui::color(ftxui::Color::GrayLight),
                amplitude_input->Render(),
                ftxui::text("Persistence") | ftxui::color(ftxui::Color::GrayLight),
                persistence_input->Render()
            });
        });
        auto visible_shared_fields = ftxui::Maybe(shared_generation_renderer, [&]
        {
            return generation_index == 0 || generation_index == 5;
        });
        auto visible_spawn_chest = ftxui::Maybe(spawn_chest_input, [&]
        {
            return generation_index == 0;
        });
        WorldSetup setup;
        auto submit_world = [&]
        {
            auto trim = [](std::string value)
            {
                const auto first = value.find_first_not_of(" \t\r\n");
                if (first == std::string::npos) return std::string{};
                const auto last = value.find_last_not_of(" \t\r\n");
                return value.substr(first, last - first + 1);
            };
            auto parse_float = [&](const std::string& value,
                                   const char* label,
                                   float& result)
            {
                try
                {
                    std::size_t parsed = 0;
                    const float number = std::stof(value, &parsed);
                    if (parsed != value.size() || !std::isfinite(number))
                    {
                        error_text = std::string("Invalid ") + label + ".";
                        return false;
                    }
                    result = number;
                    return true;
                }
                catch (const std::exception&)
                {
                    error_text = std::string("Invalid ") + label + ".";
                    return false;
                }
            };

            setup.name = trim(name);
            if (setup.name.empty())
            {
                error_text = "World name is required.";
                return;
            }
            if (setup.name == "." || setup.name == ".."
                || setup.name.find_first_of("/\\") != std::string::npos)
            {
                error_text = "World name must be a single folder name.";
                return;
            }
            if (generation_index < 0
                || generation_index >= static_cast<int>(generation_options.size()))
            {
                error_text = "Select a valid generation mode.";
                return;
            }

            const auto target = ctx.server_dir / "worlds" / setup.name;
            if (std::filesystem::exists(target))
            {
                error_text = "A world with that name already exists.";
                return;
            }

            static thread_local std::mt19937 rng(std::random_device{}());
            setup.seed = static_cast<uint32_t>(rng());
            if (!trim(seed_text).empty())
            {
                try
                {
                    const std::string value = trim(seed_text);
                    std::size_t parsed = 0;
                    const auto seed = std::stoull(value, &parsed);
                    if (parsed != value.size() || seed > std::numeric_limits<uint32_t>::max())
                    {
                        error_text = "Seed must be an unsigned 32-bit integer.";
                        return;
                    }
                    setup.seed = static_cast<uint32_t>(seed);
                }
                catch (const std::exception&)
                {
                    error_text = "Seed must be an unsigned 32-bit integer.";
                    return;
                }
            }

            const auto generation_type = [generation_index]
            {
                switch (generation_index)
                {
                    case 1: return GenerationType::Flat;
                    case 2: return GenerationType::DungeonShooter;
                    case 3: return GenerationType::Skygrid;
                    case 4: return GenerationType::Randomizer;
                    case 5: return GenerationType::Noodle;
                    case 6: return GenerationType::Legacy;
                    default: return GenerationType::Normal;
                }
            }();
            setup.generation = defaultGenerationProperties(generation_type);

            if (generation_type == GenerationType::Normal
                || generation_type == GenerationType::Noodle)
            {
                if (!parse_float(base_height, "base height", setup.generation.base_height)
                    || !parse_float(height_scale, "height scale", setup.generation.height_scale)
                    || !parse_float(frequency, "frequency", setup.generation.frequency)
                    || !parse_float(amplitude, "amplitude", setup.generation.amplitude)
                    || !parse_float(persistence, "persistence", setup.generation.persistence))
                    return;

                if (generation_type == GenerationType::Normal)
                {
                    setup.generation.spawn_item_chest_column = spawn_chest;
                }
                else if (!parse_float(
                             noodle_threshold,
                             "noodle threshold",
                             setup.generation.noodle_threshold))
                {
                    return;
                }
            }
            else if (generation_type == GenerationType::Flat)
            {
                std::vector<BlockKey> available_blocks;
                for (const auto& block : gameRegistries().blocks.all())
                    if (!block.key.empty()) available_blocks.push_back(block.key);

                std::vector<FlatWorldLayer> layers;
                std::istringstream input(flat_layers_text);
                std::string item;
                while (std::getline(input, item, ','))
                {
                    item = trim(std::move(item));
                    if (item.empty())
                    {
                        error_text = "Flat layers must use block_key=count entries separated by commas.";
                        return;
                    }
                    const auto separator = item.find('=');
                    if (separator == std::string::npos)
                    {
                        error_text = "Flat layers must use block_key=count entries.";
                        return;
                    }
                    const std::string block = trim(item.substr(0, separator));
                    const std::string count_text = trim(item.substr(separator + 1));
                    if (std::find(available_blocks.begin(), available_blocks.end(), block)
                        == available_blocks.end())
                    {
                        error_text = "Unknown flat layer block: " + block;
                        return;
                    }
                    try
                    {
                        std::size_t parsed = 0;
                        const int count = std::stoi(count_text, &parsed);
                        if (parsed != count_text.size() || count < 1 || count > CHUNK_HEIGHT)
                        {
                            error_text = "Flat layer counts must be between 1 and "
                                + std::to_string(CHUNK_HEIGHT) + ".";
                            return;
                        }
                        layers.push_back({block, count});
                    }
                    catch (const std::exception&)
                    {
                        error_text = "Flat layer counts must be whole numbers.";
                        return;
                    }
                }
                if (!flat_layers_text.empty() && layers.empty())
                {
                    error_text = "Enter at least one valid flat layer or leave the field empty.";
                    return;
                }
                setup.generation.flat_layers = std::move(layers);
            }

            setup.packs.clear();
            for (const auto& pack : pack_choices)
                if (pack.selected || pack.required) setup.packs.push_back(pack.id);
            setup.make_active = make_active;
            accepted = true;
            screen.Exit();
        };
        auto create_button = ftxui::Button("Create world", submit_world);
        auto cancel_button = ftxui::Button("Cancel", [&] { screen.Exit(); });
        auto actions = ftxui::Container::Horizontal({create_button, cancel_button});
        auto actions_renderer = ftxui::Renderer(actions, [&]
        {
            return ftxui::hbox({
                create_button->Render(),
                ftxui::text("  "),
                cancel_button->Render()
            });
        });

        auto flat_layer_field = ftxui::Renderer(flat_layers_input, [&]
        {
            return ftxui::vbox({
                ftxui::text("Flat layers (bottom-to-top, block_key=count, comma-separated)")
                    | ftxui::color(ftxui::Color::GrayLight),
                flat_layers_input->Render()
            });
        });
        auto visible_flat_layers = ftxui::Maybe(flat_layer_field, [&]
        {
            return generation_index == 1;
        });
        auto noodle_field = ftxui::Renderer(noodle_threshold_input, [&]
        {
            return ftxui::vbox({
                ftxui::text("Noodle threshold") | ftxui::color(ftxui::Color::GrayLight),
                noodle_threshold_input->Render()
            });
        });
        auto visible_noodle_threshold = ftxui::Maybe(noodle_field, [&]
        {
            return generation_index == 5;
        });

        auto controls = ftxui::Container::Vertical({
            name_input,
            seed_input,
            generation_input,
            visible_shared_fields,
            visible_spawn_chest,
            visible_noodle_threshold,
            visible_flat_layers,
            packs_renderer,
            make_active_input,
            actions_renderer
        });
        auto renderer = ftxui::Renderer(controls, [&]
        {
            return ftxui::vbox({
                ftxui::text("CREATE WORLD") | ftxui::bold | ftxui::color(ftxui::Color::Cyan),
                ftxui::text("Tab/Shift+Tab to move, F1-F7 choose generator, F10 create, Esc cancel.")
                    | ftxui::color(ftxui::Color::GrayLight),
                ftxui::hbox({
                    ftxui::vbox({
                        ftxui::text("World name"),
                        name_input->Render(),
                        ftxui::text("Seed (blank = random)"),
                        seed_input->Render(),
                        ftxui::text("Generation mode"),
                        generation_input->Render(),
                        visible_shared_fields->Render(),
                        visible_spawn_chest->Render(),
                        visible_noodle_threshold->Render(),
                        visible_flat_layers->Render()
                    }) | ftxui::border | ftxui::flex,
                    ftxui::vbox({
                        ftxui::text("Content packs") | ftxui::bold,
                        packs_renderer->Render() | ftxui::size(ftxui::HEIGHT, ftxui::LESS_THAN, 12),
                        make_active_input->Render()
                    }) | ftxui::border | ftxui::size(ftxui::WIDTH, ftxui::LESS_THAN, 42)
                }) | ftxui::flex,
                ftxui::text(error_text) | ftxui::color(ftxui::Color::Red),
                actions_renderer->Render(),
                ftxui::text("Flat layer syntax: block_key=count,block_key=count")
                    | ftxui::color(ftxui::Color::GrayLight)
            });
        });
        auto component = ftxui::CatchEvent(renderer, [&](ftxui::Event event)
        {
            int selected_generation = -1;
            if (event == ftxui::Event::F1) selected_generation = 0;
            else if (event == ftxui::Event::F2) selected_generation = 1;
            else if (event == ftxui::Event::F3) selected_generation = 2;
            else if (event == ftxui::Event::F4) selected_generation = 3;
            else if (event == ftxui::Event::F5) selected_generation = 4;
            else if (event == ftxui::Event::F6) selected_generation = 5;
            else if (event == ftxui::Event::F7) selected_generation = 6;

            if (selected_generation >= 0)
            {
                generation_index = selected_generation;
                screen.RequestAnimationFrame();
                return true;
            }
            if (event == ftxui::Event::F10)
            {
                submit_world();
                return true;
            }
            if (event == ftxui::Event::Escape)
            {
                screen.Exit();
                return true;
            }
            return false;
        });

        try
        {
            screen.Loop(component);
        }
        catch (const std::exception& e)
        {
            logServer(LogLevel::Error, "World wizard failed: ", e.what());
            return false;
        }
        if (!accepted) return false;

        const auto target = ctx.server_dir / "worlds" / setup.name;
        bool target_created = false;
        try
        {
            std::filesystem::create_directories(target.parent_path());
            if (!std::filesystem::create_directory(target))
                throw std::runtime_error("a world with that name already exists");
            target_created = true;

            std::string pack_error;
            if (!writeWorldPackManifest(target, setup.packs, pack_error))
                throw std::runtime_error(pack_error);
            ServerWorld fresh(setup.name, target, setup.seed, setup.generation);
        }
        catch (const std::exception& e)
        {
            logServer(LogLevel::Error, "World creation failed: ", e.what());
            if (target_created)
            {
                std::error_code ec;
                std::filesystem::remove_all(target, ec);
            }
            return false;
        }

        if (setup.make_active)
        {
            ctx.config.world_name = setup.name;
            saveServerConfig(ctx.server_dir, ctx.config);
        }
        if (!hasInteractiveTerminal())
        {
            logServer(LogLevel::Success, setup.make_active
                ? "Created and selected world '" : "Created world '",
                setup.name, "' with seed ", setup.seed);
        }
        return true;
    }

    bool runCreateWorldWizardCli(MenuContext& ctx)
    {
        printRule("CREATE WORLD");

        std::string name;
        while (name.empty())
        {
            name = promptLine("world name", "");
            if (name.empty())
            {
                std::cout << c::yellow() << "  name is required (empty line to cancel again to abort)" << c::reset() << '\n';
                std::string retry = promptLine("abort?", "n");
                if (!retry.empty() && (retry[0] == 'y' || retry[0] == 'Y')) return false;
            }
        }

        auto target = ctx.server_dir / "worlds" / name;
        if (std::filesystem::exists(target))
        {
            std::cout << c::red() << "  a world named `" << name << "` already exists" << c::reset() << '\n';
            return false;
        }

        std::string seed_text = promptLine("seed (blank = random)", "");
        static thread_local std::mt19937 rng(std::random_device{}());
        unsigned int seed = static_cast<unsigned int>(rng());
        if (!seed_text.empty())
        {
            try { seed = static_cast<unsigned int>(std::stoul(seed_text)); }
            catch (...)
            {
                std::cout << c::yellow() << "  bad seed, using random" << c::reset() << '\n';
            }
        }

        int mode_idx = promptChoice(
            "generation mode",
            {"normal", "flat", "dungeon shooter", "skygrid", "randomizer", "noodle", "legacy"},
            0);

        GenerationProperties props = defaultGenerationProperties(GenerationType::Normal);

        if (mode_idx == 1) props.type = GenerationType::Flat;
        else if (mode_idx == 2) props.type = GenerationType::DungeonShooter;
        else if (mode_idx == 3) props.type = GenerationType::Skygrid;
        else if (mode_idx == 4) props.type = GenerationType::Randomizer;
        else if (mode_idx == 5) props.type = GenerationType::Noodle;
        else if (mode_idx == 6) props.type = GenerationType::Legacy;
        else props.type = GenerationType::Normal;

        if (props.type == GenerationType::Normal || props.type == GenerationType::Noodle)
        {
            auto parseFloat = [](const std::string& s, float def) -> float
            {
                try { return std::stof(s); } catch (...) { return def; }
            };
            props.base_height  = parseFloat(promptLine("base height",  std::to_string(props.base_height)),  props.base_height);
            props.height_scale = parseFloat(promptLine("height scale", std::to_string(props.height_scale)), props.height_scale);
            props.frequency    = parseFloat(promptLine("frequency",    std::to_string(props.frequency)),    props.frequency);
            props.amplitude    = parseFloat(promptLine("amplitude",    std::to_string(props.amplitude)),    props.amplitude);
            props.persistence  = parseFloat(promptLine("persistence",  std::to_string(props.persistence)),  props.persistence);
            if (props.type == GenerationType::Normal)
                props.spawn_item_chest_column = promptYesNo("spawn item chest column at (0, surface)?", false);
            else
                props.noodle_threshold = parseFloat(
                    promptLine("noodle threshold", std::to_string(props.noodle_threshold)),
                    props.noodle_threshold);
        }
        else if (props.type == GenerationType::Flat)
        {
            if (promptYesNo("edit flat layers?", false))
            {
                runFlatLayerEditor(props.flat_layers);
            }
        }
        else
        {
            std::cout << c::dim() << "  (" << generationTypeLabel(props.type) << " uses only the seed)" << c::reset() << '\n';
        }

        const std::vector<std::string> selected_packs = selectWorldPacks();
        std::cout << '\n' << c::dim() << "  generating..." << c::reset() << '\n';

        try
        {
            std::filesystem::create_directories(target);
            std::string pack_error;
            if (!writeWorldPackManifest(target, selected_packs, pack_error))
                throw std::runtime_error(pack_error);
            // Constructor saves manifest + initial spawn chunks to disk.
            ServerWorld fresh(name, target, seed, props);
        }
        catch (const std::exception& e)
        {
            logServer(LogLevel::Error, "World creation failed: ", e.what());
            std::error_code ec;
            std::filesystem::remove_all(target, ec);
            return false;
        }

        if (promptYesNo("set as active world?", true))
        {
            ctx.config.world_name = name;
            saveServerConfig(ctx.server_dir, ctx.config);
            std::cout << c::green() << "  active world -> " << name << c::reset() << '\n';
        }
        else
        {
            std::cout << c::green() << "  created " << name << c::reset() << '\n';
        }
        return true;
    }

    bool runCreateWorldWizard(MenuContext& ctx)
    {
        return hasInteractiveTerminal()
            ? runCreateWorldWizardFTXUI(ctx)
            : runCreateWorldWizardCli(ctx);
    }

    enum class MenuAction { Continue, Start, Exit };

    MenuAction dispatchMenuCommand(MenuContext& ctx, const std::string& raw)
    {
        std::string line = raw;
        while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back()))) line.pop_back();
        while (!line.empty() && std::isspace(static_cast<unsigned char>(line.front()))) line.erase(line.begin());

        if (line.empty()) return MenuAction::Continue;

        std::istringstream parts(line);
        std::string verb;
        parts >> verb;
        std::transform(verb.begin(), verb.end(), verb.begin(),
                       [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });

        if      (verb == "1") verb = "start";
        else if (verb == "2") verb = "create";
        else if (verb == "3") verb = "worlds";
        else if (verb == "4") verb = "config";
        else if (verb == "5") verb = "help";
        else if (verb == "0") verb = "quit";

        if (verb == "help" || verb == "?")              { cmdHelp(); return MenuAction::Continue; }
        if (verb == "worlds" || verb == "list" || verb == "ls")
        {
            cmdWorlds(ctx);
            return MenuAction::Continue;
        }
        if (verb == "config")                           { cmdConfig(ctx); return MenuAction::Continue; }
        if (verb == "set")                              { cmdSet(ctx, parts); return MenuAction::Continue; }
        if (verb == "select")                           { cmdSelect(ctx, parts); return MenuAction::Continue; }
        if (verb == "create" || verb == "new")          { runCreateWorldWizard(ctx); return MenuAction::Continue; }
        if (verb == "exit" || verb == "quit" || verb == "q") return MenuAction::Exit;
        if (verb == "start" || verb == "run")
        {
            if (ctx.config.world_name.empty())
            {
                std::cout << c::red() << "  no active world — use `create` or `select <name>` first"
                          << c::reset() << '\n';
                return MenuAction::Continue;
            }
            return MenuAction::Start;
        }

        std::cout << c::yellow() << "  unknown command `" << verb << "` — try `help`"
                  << c::reset() << '\n';
        return MenuAction::Continue;
    }

    class ScopedStreamRedirect
    {
    public:
        ScopedStreamRedirect(std::ostream& stream, std::streambuf* replacement)
            : stream_(stream), previous_(stream.rdbuf(replacement)) {}

        ~ScopedStreamRedirect()
        {
            stream_.rdbuf(previous_);
        }

        ScopedStreamRedirect(const ScopedStreamRedirect&) = delete;
        ScopedStreamRedirect& operator=(const ScopedStreamRedirect&) = delete;

    private:
        std::ostream& stream_;
        std::streambuf* previous_;
    };

    std::string stripAnsiCodes(const std::string& text)
    {
        std::string result;
        result.reserve(text.size());
        for (std::size_t i = 0; i < text.size(); ++i)
        {
            if (text[i] == '\x1b' && i + 1 < text.size() && text[i + 1] == '[')
            {
                i += 2;
                while (i < text.size() && text[i] != 'm') ++i;
                continue;
            }
            result.push_back(text[i]);
        }
        return result;
    }

    bool selectWorldFTXUI(MenuContext& ctx, std::string& notice)
    {
        const auto worlds = listWorldDirs(ctx.server_dir);
        if (worlds.empty())
        {
            notice = "No worlds are available. Choose Create world first.";
            return false;
        }

        int selected = 0;
        const auto active = std::find(worlds.begin(), worlds.end(), ctx.config.world_name);
        if (active != worlds.end()) selected = static_cast<int>(active - worlds.begin());

        bool confirmed = false;
        auto screen = ftxui::ScreenInteractive::Fullscreen();
        auto options = ftxui::MenuOption::Vertical();
        options.on_enter = [&]
        {
            confirmed = true;
            screen.Exit();
        };
        auto menu = ftxui::Menu(&worlds, &selected, options);
        auto renderer = ftxui::Renderer(menu, [&]
        {
            return ftxui::vbox({
                ftxui::text("SELECT ACTIVE WORLD") | ftxui::bold | ftxui::color(ftxui::Color::Cyan),
                ftxui::text("Use arrows and Enter to select. Esc returns to the server menu.")
                    | ftxui::color(ftxui::Color::GrayLight),
                menu->Render() | ftxui::border | ftxui::flex
            });
        });
        auto component = ftxui::CatchEvent(renderer, [&](ftxui::Event event)
        {
            if (event == ftxui::Event::Escape)
            {
                screen.Exit();
                return true;
            }
            return false;
        });
        screen.Loop(component);

        if (!confirmed) return false;
        ctx.config.world_name = worlds[static_cast<std::size_t>(selected)];
        saveServerConfig(ctx.server_dir, ctx.config);
        notice = "Active world set to " + ctx.config.world_name + '.';
        return true;
    }

    bool editServerConfigFTXUI(MenuContext& ctx, std::string& notice)
    {
        std::string server_name = ctx.config.server_name;
        std::string description = ctx.config.server_description;
        std::string tags;
        for (std::size_t i = 0; i < ctx.config.tags.size(); ++i)
        {
            if (i != 0) tags += ", ";
            tags += ctx.config.tags[i];
        }
        std::string max_players = std::to_string(ctx.config.max_players);
        std::string port = std::to_string(ctx.config.port);
        std::string tick_rate = std::to_string(ctx.config.tick_rate);
        std::string max_ticks_per_frame = std::to_string(ctx.config.max_ticks_per_frame);
        bool notify_player_join = ctx.config.notify_player_join;
        std::string error_text;
        bool accepted = false;

        auto screen = ftxui::ScreenInteractive::Fullscreen();
        ftxui::InputOption input_options;
        input_options.multiline = false;
        auto name_input = ftxui::Input(&server_name, "server name", input_options);
        auto description_input = ftxui::Input(&description, "description", input_options);
        auto tags_input = ftxui::Input(&tags, "pvp, smp", input_options);
        auto players_input = ftxui::Input(&max_players, "20", input_options);
        auto port_input = ftxui::Input(&port, "34500", input_options);
        auto tick_input = ftxui::Input(&tick_rate, "120", input_options);
        auto max_ticks_input = ftxui::Input(&max_ticks_per_frame, "10", input_options);
        auto notify_input = ftxui::Checkbox("Notify when players join", &notify_player_join);

        auto submit = [&]
        {
            const auto trim = [](const std::string& value)
            {
                const auto first = value.find_first_not_of(" \t\r\n");
                if (first == std::string::npos) return std::string{};
                const auto last = value.find_last_not_of(" \t\r\n");
                return value.substr(first, last - first + 1);
            };
            const auto parse_unsigned = [&](const std::string& text,
                                            uint64_t max,
                                            const char* label,
                                            uint64_t& value)
            {
                try
                {
                    const std::string trimmed = trim(text);
                    std::size_t parsed = 0;
                    const uint64_t number = std::stoull(trimmed, &parsed);
                    if (trimmed.empty() || parsed != trimmed.size() || number == 0 || number > max)
                        throw std::invalid_argument("out of range");
                    value = number;
                    return true;
                }
                catch (const std::exception&)
                {
                    error_text = std::string("Invalid ") + label + ".";
                    return false;
                }
            };

            if (trim(server_name).empty())
            {
                error_text = "Server name is required.";
                return;
            }

            uint64_t parsed_players = 0;
            uint64_t parsed_port = 0;
            uint64_t parsed_tick_rate = 0;
            uint64_t parsed_max_ticks = 0;
            if (!parse_unsigned(max_players, std::numeric_limits<uint32_t>::max(),
                                "max players", parsed_players)
                || !parse_unsigned(port, std::numeric_limits<uint16_t>::max(),
                                   "port", parsed_port)
                || !parse_unsigned(tick_rate, std::numeric_limits<uint16_t>::max(),
                                   "tick rate", parsed_tick_rate)
                || !parse_unsigned(max_ticks_per_frame, std::numeric_limits<uint32_t>::max(),
                                   "max ticks per frame", parsed_max_ticks))
                return;

            ServerConfig updated = ctx.config;
            updated.server_name = trim(server_name);
            updated.server_description = description;
            updated.tags.clear();
            std::istringstream tag_values(tags);
            std::string tag;
            while (std::getline(tag_values, tag, ','))
            {
                tag = trim(tag);
                if (!tag.empty()) updated.tags.push_back(std::move(tag));
            }
            updated.max_players = static_cast<uint32_t>(parsed_players);
            updated.port = static_cast<uint16_t>(parsed_port);
            updated.tick_rate = static_cast<uint16_t>(parsed_tick_rate);
            updated.max_ticks_per_frame = static_cast<uint32_t>(parsed_max_ticks);
            updated.notify_player_join = notify_player_join;
            ctx.config = std::move(updated);
            saveServerConfig(ctx.server_dir, ctx.config);
            accepted = true;
            screen.Exit();
        };

        auto save_button = ftxui::Button("Save config", submit);
        auto cancel_button = ftxui::Button("Cancel", [&] { screen.Exit(); });
        auto buttons = ftxui::Container::Horizontal({save_button, cancel_button});
        auto controls = ftxui::Container::Vertical({
            name_input, description_input, tags_input, players_input, port_input,
            tick_input, max_ticks_input, notify_input, buttons
        });
        const auto input_row = [](const char* label, const ftxui::Component& input)
        {
            return ftxui::hbox({
                ftxui::text(label) | ftxui::size(ftxui::WIDTH, ftxui::LESS_THAN, 24),
                input->Render() | ftxui::border | ftxui::flex
            });
        };
        auto renderer = ftxui::Renderer(controls, [&]
        {
            return ftxui::vbox({
                ftxui::text("EDIT SERVER CONFIG") | ftxui::bold | ftxui::color(ftxui::Color::Cyan),
                ftxui::text("World selection is managed separately from server settings."),
                input_row("Server name", name_input),
                input_row("Description", description_input),
                input_row("Tags (comma-separated)", tags_input),
                input_row("Max players", players_input),
                input_row("Port", port_input),
                input_row("Tick rate", tick_input),
                input_row("Max ticks per frame", max_ticks_input),
                notify_input->Render(),
                ftxui::hbox({save_button->Render(), ftxui::text("  "), cancel_button->Render()}),
                ftxui::text(error_text) | ftxui::color(ftxui::Color::Red),
                ftxui::text("Enter saves. Esc cancels.") | ftxui::color(ftxui::Color::GrayLight)
            }) | ftxui::center;
        });
        auto component = ftxui::CatchEvent(renderer, [&](ftxui::Event event)
        {
            if (event == ftxui::Event::Return)
            {
                submit();
                return true;
            }
            if (event == ftxui::Event::Escape)
            {
                screen.Exit();
                return true;
            }
            return false;
        });
        screen.Loop(component);
        notice = accepted ? "Server config saved." : "Config editing cancelled.";
        return accepted;
    }

    bool runPreServerMenuFTXUI(MenuContext& ctx)
    {
        const std::vector<std::string> menu_entries{
            "Start server",
            "Create world",
            "Select active world",
            "List worlds",
            "Edit server config",
            "Help",
            "Quit"
        };
        std::string notice = "Choose an action or enter a menu command.";

        while (g_running)
        {
            int selected = 0;
            bool action_selected = false;
            bool command_submitted = false;
            bool exit_requested = false;
            std::string command_text;

            auto screen = ftxui::ScreenInteractive::Fullscreen();
            auto menu_options = ftxui::MenuOption::Vertical();
            menu_options.on_enter = [&]
            {
                action_selected = true;
                screen.Exit();
            };
            auto menu = ftxui::Menu(&menu_entries, &selected, menu_options);
            ftxui::InputOption input_options;
            input_options.multiline = false;
            auto command = ftxui::Input(&command_text, "e.g. set port 34500", input_options);
            auto command_input = ftxui::CatchEvent(command, [&](ftxui::Event event)
            {
                if (event == ftxui::Event::Return)
                {
                    command_submitted = true;
                    screen.Exit();
                    return true;
                }
                return false;
            });
            auto controls = ftxui::Container::Vertical({menu, command_input});
            auto renderer = ftxui::Renderer(controls, [&]
            {
                std::ostringstream profile;
                profile << ctx.config.server_name << "\n"
                        << ctx.config.server_description << "\n\n"
                        << "World: " << (ctx.config.world_name.empty() ? "<none>" : ctx.config.world_name) << "\n"
                        << "Port: " << ctx.config.port
                        << " | Tick: " << ctx.config.tick_rate << " Hz"
                        << " | Max players: " << ctx.config.max_players;

                return ftxui::vbox({
                    ftxui::text("BLOCKBIT DEDICATED SERVER") | ftxui::bold | ftxui::color(ftxui::Color::Cyan),
                    ftxui::hbox({
                        ftxui::vbox({
                            ftxui::text("SERVER PROFILE") | ftxui::bold,
                            ftxui::paragraph(profile.str()) | ftxui::border,
                            ftxui::text(""),
                            ftxui::text(notice) | ftxui::color(ftxui::Color::Yellow)
                        }) | ftxui::flex,
                        ftxui::vbox({
                            ftxui::text("ACTIONS") | ftxui::bold,
                            menu->Render() | ftxui::border | ftxui::flex
                        }) | ftxui::size(ftxui::WIDTH, ftxui::LESS_THAN, 34)
                    }) | ftxui::flex,
                    ftxui::text("Command") | ftxui::bold,
                    command_input->Render() | ftxui::border,
                    ftxui::text("Arrows/Enter select actions. Tab moves to the command field. Esc quits.")
                        | ftxui::color(ftxui::Color::GrayLight)
                });
            });
            auto component = ftxui::CatchEvent(renderer, [&](ftxui::Event event)
            {
                if (event == ftxui::Event::Escape)
                {
                    exit_requested = true;
                    screen.Exit();
                    return true;
                }
                return false;
            });

            screen.Loop(component);
            if (exit_requested || !g_running) return false;

            if (command_submitted)
            {
                std::istringstream command_parts(command_text);
                std::string verb;
                command_parts >> verb;
                std::transform(verb.begin(), verb.end(), verb.begin(),
                               [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });

                MenuAction action = MenuAction::Continue;
                if (verb == "create" || verb == "new" || verb == "2")
                {
                    action = dispatchMenuCommand(ctx, command_text);
                    notice = "World creation finished.";
                }
                else
                {
                    std::ostringstream captured_out;
                    std::ostringstream captured_err;
                    {
                        ScopedStreamRedirect out_redirect(std::cout, captured_out.rdbuf());
                        ScopedStreamRedirect err_redirect(std::cerr, captured_err.rdbuf());
                        action = dispatchMenuCommand(ctx, command_text);
                    }
                    notice = stripAnsiCodes(captured_out.str() + captured_err.str());
                    if (notice.empty()) notice = "Command completed.";
                }

                if (action == MenuAction::Start)
                {
                    if (ctx.config.world_name.empty())
                    {
                        notice = "No active world. Create or select a world first.";
                        continue;
                    }
                    return true;
                }
                if (action == MenuAction::Exit) return false;
                continue;
            }

            if (!action_selected) return false;
            switch (selected)
            {
                case 0:
                    if (ctx.config.world_name.empty())
                    {
                        notice = "No active world. Create or select a world first.";
                        break;
                    }
                    return true;
                case 1:
                    runCreateWorldWizardFTXUI(ctx);
                    notice = "World creation finished.";
                    break;
                case 2:
                    selectWorldFTXUI(ctx, notice);
                    break;
                case 3:
                {
                    const auto worlds = listWorldDirs(ctx.server_dir);
                    std::ostringstream out;
                    if (worlds.empty()) out << "No worlds yet. Choose Create world.";
                    else
                    {
                        for (const auto& world : worlds)
                            out << (world == ctx.config.world_name ? "* " : "  ") << world << '\n';
                    }
                    notice = out.str();
                    break;
                }
                case 4:
                    editServerConfigFTXUI(ctx, notice);
                    break;
                case 5:
                    notice = "Commands: start, create, worlds, select <name|index>, config, "
                             "set <key> <value>, help, quit.";
                    break;
                default:
                    return false;
            }
        }
        return false;
    }

    // Returns true to proceed to server start, false if the operator chose exit
    // (or stdin was closed).
    bool runPreServerMenu(MenuContext& ctx)
    {
        if (hasInteractiveTerminal()) return runPreServerMenuFTXUI(ctx);

        printBanner(ctx.server_dir, ctx.config);
        std::cout << '\n' << c::dim()
                  << "  Choose an action or enter a command."
                  << c::reset() << '\n';
        printMenuOptions();

        while (g_running)
        {
            std::cout << '\n';
            printPrompt();

            auto maybe_line = stdinQueue().get();
            if (!maybe_line)
            {
                std::cout << '\n' << c::dim() << "  stdin closed, exiting." << c::reset() << '\n';
                return false;
            }
            std::string line = std::move(*maybe_line);

            MenuAction action = dispatchMenuCommand(ctx, line);
            if (action == MenuAction::Exit)  return false;
            if (action == MenuAction::Start) return true;
        }
        return false;
    }

    // ---------- in-server command loop ----------

    void processStdinCommand(GameServer& server,
                             const std::string& line,
                             ServerConsoleModel& console_model)
    {
        if (line.empty()) return;

        console_model.addLog({
            std::chrono::system_clock::now(),
            ServerConsoleLogLevel::Command,
            ServerConsoleLogSource::Admin,
            "> " + line
        });

        std::string normalized_line = line;
        std::transform(normalized_line.begin(), normalized_line.end(), normalized_line.begin(),
                       [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        if (normalized_line == "stop" || normalized_line == "shutdown" || normalized_line == "quit")
        {
            g_stop_requested = true;
            return;
        }

        // Allow operators typing with or without the leading '/'.
        std::string raw = (line[0] == '/') ? line.substr(1) : line;
        std::wstring wide(raw.begin(), raw.end());

        StdoutCommandSink sink(&server.getWorld(), &server);

        try
        {
            executeCommandLine(wide, sink);
        }
        catch (const CommandException& exception)
        {
            logServer(LogLevel::Error, exception.message);
        }
        catch (const std::exception& exception)
        {
            logServer(LogLevel::Error, "Command exception: ", exception.what());
        }
    }
}

int main(int argc, char* argv[])
{
    detectAnsiSupport();
    registerBuiltinItemDataComponents();
    std::signal(SIGINT,  signalHandler);
    std::signal(SIGTERM, signalHandler);

    CliArgs args;
    if (!parseArgs(argc, argv, args))
    {
        printUsage();
        return 1;
    }

    if (args.show_help)
    {
        printUsage();
        return 0;
    }

    if (args.server_dir.empty())
    {
        auto server_dir = promptServerDirectory();
        if (!server_dir) return 1;
        args.server_dir = std::move(*server_dir);
    }

    if (!hasInteractiveTerminal())
        logServer(LogLevel::Info, "Blockbit Dedicated Server ", __DATE__, ' ', __TIME__, " build");

    std::error_code dir_ec;
    bool dir_exists = std::filesystem::exists(args.server_dir, dir_ec);
    bool has_config = dir_exists && std::filesystem::exists(args.server_dir / "config.json", dir_ec);

    ServerConfig config;

    if (args.init)
    {
        if (has_config)
        {
            auto existing = loadServerConfig(args.server_dir);
            if (existing.has_value()) config = *existing;
        }

        if (!initializeServerDir(args, config)) return 1;
    }
    else
    {
        if (!has_config)
        {
            logServer(LogLevel::Error, "No config.json in ", args.server_dir,
                      ". Pass --init to create a new server directory here.");
            return 1;
        }

        auto loaded = loadServerConfig(args.server_dir);
        if (!loaded.has_value())
        {
            logServer(LogLevel::Error, "Could not load ", args.server_dir / "config.json", '.');
            return 1;
        }
        config = *loaded;
    }

    EffectRegistry::init();
    StructureRegistry::init();
    registerVanillaContent();

    MenuContext ctx{args.server_dir, std::move(config)};

    while (g_running)
    {
        if (!runPreServerMenu(ctx))
        {
            logServer(LogLevel::Success, "Clean shutdown complete.");
            return 0;
        }

        config = ctx.config; // picked up any menu edits
        if (config.world_name.empty())
        {
            logServer(LogLevel::Error, "config.json has no world_name.");
            continue;
        }

        std::unique_ptr<GameServer> server;
        ServerConsoleModel console_model;
        std::unique_ptr<ServerConsoleRedirect> console_redirect;

        try
        {
            auto world_path = args.server_dir / "worlds" / config.world_name;
            bool world_exists = std::filesystem::exists(world_path);

            if (world_exists)
            {
                auto pack_check = PackLoader::validateWorldPacks(world_path);
                if (!pack_check.ok)
                {
                    logServer(LogLevel::Error, "Refusing to load world '", config.world_name,
                              "': ", pack_check.reason);
                    continue;
                }
                if (!pack_check.reason.empty())
                    logServer(LogLevel::Warning, pack_check.reason);
                std::string pack_update_error;
                if (!PackLoader::updateWorldPacks(world_path, pack_update_error))
                {
                    logServer(LogLevel::Error, "Cannot update world pack snapshot: ", pack_update_error);
                    continue;
                }
            }

            if (hasInteractiveTerminal())
                console_redirect = std::make_unique<ServerConsoleRedirect>(console_model);

            auto transport = makeServerTransport(config.port);

            if (world_exists)
            {
                server = std::make_unique<GameServer>(args.server_dir, world_path, std::move(transport));
                logServer(LogLevel::Success, "Loaded world '", config.world_name,
                          "' on port ", config.port);
            }
            else
            {
                // Legacy path: config pointed at a world that doesn't exist on disk
                // yet. Generate it now from config.generation / config.seed, matching
                // the old one-shot behaviour.
                static thread_local std::mt19937 fallback_rng(std::random_device{}());
                unsigned int seed = config.seed.value_or(static_cast<unsigned int>(fallback_rng()));
                GenerationProperties props = config.generation.value_or(defaultGenerationProperties(GenerationType::Normal));

                std::filesystem::create_directories(world_path);

                server = std::make_unique<GameServer>(args.server_dir, config.world_name, seed, props, std::move(transport));
                std::vector<std::string> selected_packs;
                for (const auto& pack : gameRegistries().loaded_packs)
                    selected_packs.push_back(pack.id);
                std::string pack_error;
                if (!writeWorldPackManifest(world_path, selected_packs, pack_error))
                    throw std::runtime_error(pack_error);
                logServer(LogLevel::Success, "Created new world '", config.world_name,
                          "' with seed ", seed, " on port ", config.port);

                if (!config.seed.has_value() || !config.generation.has_value())
                {
                    config.seed = seed;
                    config.generation = props;
                    saveServerConfig(args.server_dir, config);
                    ctx.config = config;
                }
            }

            server->applyServerName(config.server_name);
            server->applyServerDescription(config.server_description);
            server->applyServerTags(config.tags);
            server->applyMaxPlayers(config.max_players);
            server->applyTickRate(config.tick_rate);
            server->applyMaxTicksPerFrame(config.max_ticks_per_frame);
            server->applyJoinNotification(config.notify_player_join);

            server->onChatBroadcast = [](std::wstring message)
            {
                std::string narrow(message.begin(), message.end());
                writeAsyncLine(std::string(c::dim()) + "[Chat] " + c::reset() + narrow);
            };
        }
        catch (const std::exception& exception)
        {
            console_redirect.reset();
            logServer(LogLevel::Error, "Failed to start: ", exception.what());
            continue;
        }

        const float tick_step = server->getTickStep();
        const auto step_duration = std::chrono::duration<double>(tick_step);

        logServer(LogLevel::Info, "Tick rate: ", server->getTickRate(),
                  " Hz (step ", tick_step, "s)");
        logServer(LogLevel::Info, "Type 'stop' to return to menu, Ctrl+C to quit. "
                  "Prefix slash-commands with /, e.g. /op <nick>.");

        g_stop_requested = false;
        ServerConsoleUI console_ui(console_model, [] { g_running = false; });
        if (hasInteractiveTerminal())
        {
            try
            {
                g_tui_active = true;
                console_ui.start();
                std::signal(SIGINT, signalHandler);
                std::signal(SIGTERM, signalHandler);
            }
            catch (const std::exception& e)
            {
                console_ui.stop();
                g_tui_active = false;
                console_redirect.reset();
                logServer(LogLevel::Error, "Could not start FTXUI console: ", e.what());
            }
            const std::string ui_error = console_ui.takeError();
            if (!ui_error.empty())
            {
                console_ui.stop();
                g_tui_active = false;
                console_redirect.reset();
                logServer(LogLevel::Error, "FTXUI console stopped: ", ui_error);
            }
        }
        bool ui_active = console_ui.isRunning();
        if (!ui_active) printPrompt("server");

        auto next_tick = std::chrono::steady_clock::now();
        auto status_sample_start = next_tick;
        uint64_t ticks_since_sample = 0;
        const auto server_started_at = next_tick;

        while (g_running && !g_stop_requested && !server->isUnrecoverable())
        {
            auto now = std::chrono::steady_clock::now();
            if (now < next_tick)
            {
                std::this_thread::sleep_for(next_tick - now);
            }

            auto max_backlog = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                step_duration * static_cast<double>(server->getMaxTicksPerFrame()));
            if (std::chrono::steady_clock::now() - next_tick > max_backlog)
            {
                next_tick = std::chrono::steady_clock::now();
            }

            next_tick += std::chrono::duration_cast<std::chrono::steady_clock::duration>(step_duration);

            server->update(tick_step);
            ++ticks_since_sample;
            while (server->consumeTickSprint() && g_running && !g_stop_requested && !server->isUnrecoverable())
            {
                server->update(tick_step);
                ++ticks_since_sample;
            }

            now = std::chrono::steady_clock::now();
            const auto sample_duration = now - status_sample_start;
            if (sample_duration >= std::chrono::milliseconds(250))
            {
                ServerConsoleStatus status;
                status.server_name = config.server_name;
                status.server_description = config.server_description;
                status.tags = config.tags;
                status.world_name = config.world_name;
                status.port = config.port;
                status.tick_rate = config.tick_rate;
                status.tps = static_cast<double>(ticks_since_sample)
                    / std::chrono::duration<double>(sample_duration).count();
                status.uptime = std::chrono::duration_cast<std::chrono::seconds>(now - server_started_at);
                status.player_names = server->connectedPlayerNicknames();
                status.players = status.player_names.size();
                status.max_players = config.max_players;
                console_model.setStatus(std::move(status));
                console_ui.requestRefresh();
                ticks_since_sample = 0;
                status_sample_start = now;
            }

            if (ui_active && !console_ui.isRunning())
            {
                ui_active = false;
                console_ui.stop();
                g_tui_active = false;
                console_redirect.reset();
                std::signal(SIGINT, signalHandler);
                std::signal(SIGTERM, signalHandler);
                printPrompt("server");
            }

            for (const auto& command : console_model.takeCommands())
            {
                processStdinCommand(*server, command, console_model);
                if (!g_running || g_stop_requested) break;
            }

            while (g_running && !g_stop_requested && !ui_active)
            {
                auto line = tryReadStdinLine();
                if (!line) break;
                processStdinCommand(*server, *line, console_model);
                if (!g_running || g_stop_requested) break;
                printPrompt("server");
            }
        }

        console_ui.stop();
        g_tui_active = false;
        console_redirect.reset();
        std::signal(SIGINT, signalHandler);
        std::signal(SIGTERM, signalHandler);
        const std::string ui_error = console_ui.takeError();
        if (!ui_error.empty())
            logServer(LogLevel::Error, "FTXUI console stopped: ", ui_error);

        if (server->isUnrecoverable())
        {
            logServer(LogLevel::Error, "Shutting down after unrecoverable state.");
        }
        else if (g_stop_requested)
        {
            logServer(LogLevel::Warning, "Server stopped. Returning to menu.");
        }
        else
        {
            logServer(LogLevel::Warning, "Shutting down.");
        }

        server.reset();
    }

    logServer(LogLevel::Success, "Clean shutdown complete.");
    return 0;
}
