#include "../include/ServerConsoleUI.hpp"

#include <ftxui/component/component.hpp>
#include <ftxui/component/event.hpp>
#include <ftxui/component/screen_interactive.hpp>
#include <ftxui/dom/elements.hpp>

#include <algorithm>
#include <chrono>
#include <exception>
#include <iomanip>
#include <sstream>
#include <utility>

namespace
{
    ftxui::Color colorFor(ServerConsoleLogLevel level)
    {
        switch (level)
        {
            case ServerConsoleLogLevel::Warning: return ftxui::Color::Yellow;
            case ServerConsoleLogLevel::Error:   return ftxui::Color::Red;
            case ServerConsoleLogLevel::Command: return ftxui::Color::Magenta;
            case ServerConsoleLogLevel::Chat:    return ftxui::Color::Green;
            case ServerConsoleLogLevel::Info:
            default:                             return ftxui::Color::Cyan;
        }
    }

    const char* sourceName(ServerConsoleLogSource source)
    {
        switch (source)
        {
            case ServerConsoleLogSource::Player: return "PLAYER";
            case ServerConsoleLogSource::Admin:  return "ADMIN";
            case ServerConsoleLogSource::System:
            default:                             return "SYSTEM";
        }
    }

    std::string formatUptime(std::chrono::seconds uptime)
    {
        const auto hours = std::chrono::duration_cast<std::chrono::hours>(uptime);
        uptime -= hours;
        const auto minutes = std::chrono::duration_cast<std::chrono::minutes>(uptime);
        uptime -= minutes;

        std::ostringstream out;
        out << std::setfill('0') << std::setw(2) << hours.count() << ':'
            << std::setw(2) << minutes.count() << ':'
            << std::setw(2) << uptime.count();
        return out.str();
    }
}

ServerConsoleUI::ServerConsoleUI(ServerConsoleModel& model, std::function<void()> on_interrupt)
    : model_(model), on_interrupt_(std::move(on_interrupt))
{
}

ServerConsoleUI::~ServerConsoleUI()
{
    stop();
}

void ServerConsoleUI::start()
{
    if (thread_.joinable()) return;

    {
        std::lock_guard<std::mutex> lock(mutex_);
        ready_ = false;
        error_.clear();
        running_ = true;
    }

    thread_ = std::thread([this]
    {
        model_.setUiOutputThread(std::this_thread::get_id());
        bool exited_by_escape = false;
        try
        {
            auto screen = ftxui::ScreenInteractive::Fullscreen();
            {
                std::lock_guard<std::mutex> lock(mutex_);
                screen_ = &screen;
                ready_ = true;
            }
            started_.notify_all();

            auto input = ftxui::Input(&input_text_, "type a command");
            input = ftxui::CatchEvent(input, [this, &screen](ftxui::Event event)
            {
                if (event == ftxui::Event::Return)
                {
                    std::string command = input_text_;
                    const auto first = command.find_first_not_of(" \t\r\n");
                    if (first != std::string::npos)
                    {
                        const auto last = command.find_last_not_of(" \t\r\n");
                        command = command.substr(first, last - first + 1);
                        command_history_.push_back(command);
                        history_index_ = -1;
                        history_draft_.clear();
                        model_.submitCommand(std::move(command));
                    }
                    input_text_.clear();
                    screen.RequestAnimationFrame();
                    return true;
                }

                if (event == ftxui::Event::ArrowUp)
                {
                    if (!command_history_.empty())
                    {
                        if (history_index_ < 0)
                        {
                            history_draft_ = input_text_;
                            history_index_ = static_cast<int>(command_history_.size()) - 1;
                        }
                        else if (history_index_ > 0)
                        {
                            --history_index_;
                        }
                        input_text_ = command_history_[static_cast<std::size_t>(history_index_)];
                    }
                    return true;
                }

                if (event == ftxui::Event::ArrowDown)
                {
                    if (history_index_ >= 0)
                    {
                        ++history_index_;
                        if (history_index_ >= static_cast<int>(command_history_.size()))
                        {
                            history_index_ = -1;
                            input_text_ = history_draft_;
                        }
                        else
                        {
                            input_text_ = command_history_[static_cast<std::size_t>(history_index_)];
                        }
                    }
                    return true;
                }

                return false;
            });

            auto renderer = ftxui::Renderer(input, [this, &screen, &input]
            {
                const auto entries = model_.logs();
                const auto status = model_.status();
                const std::size_t available_rows = static_cast<std::size_t>(
                    std::max(1, screen.dimy() - 11));
                const std::size_t max_scroll = entries.size() > available_rows
                    ? entries.size() - available_rows : 0;
                log_scroll_from_bottom_ = std::min(log_scroll_from_bottom_, max_scroll);
                const std::size_t end = entries.size() - log_scroll_from_bottom_;
                const std::size_t begin = end > available_rows ? end - available_rows : 0;

                std::vector<ftxui::Element> log_lines;
                for (std::size_t i = begin; i < end; ++i)
                {
                    const auto& entry = entries[i];
                    const auto color = colorFor(entry.level);
                    log_lines.push_back(
                        ftxui::hbox({
                            ftxui::text(std::string("[") + sourceName(entry.source) + "] ") | ftxui::color(color),
                            ftxui::text(entry.text) | ftxui::color(color)
                        }));
                }
                if (log_lines.empty())
                    log_lines.push_back(ftxui::text("Waiting for server output...") | ftxui::color(ftxui::Color::GrayLight));

                std::vector<ftxui::Element> player_lines;
                player_lines.push_back(ftxui::text("Players") | ftxui::bold);
                player_lines.push_back(ftxui::separator());
                if (status.player_names.empty())
                {
                    player_lines.push_back(ftxui::text("No players"));
                }
                else
                {
                    for (const auto& name : status.player_names)
                    {
                        player_lines.push_back(ftxui::text(name));
                        player_lines.push_back(ftxui::text("  ping n/a | " + status.world_name)
                                                   | ftxui::color(ftxui::Color::GrayLight));
                    }
                }

                std::ostringstream footer;
                footer << std::fixed << std::setprecision(1)
                       << "TPS " << status.tps
                       << " | uptime " << formatUptime(status.uptime)
                       << " | players " << status.players << '/' << status.max_players
                       << " | world " << status.world_name;

                std::ostringstream profile;
                profile << "Port " << status.port
                        << " | tick " << status.tick_rate << " Hz"
                        << " | max players " << status.max_players
                        << " | tags ";
                if (status.tags.empty())
                {
                    profile << "none";
                }
                else
                {
                    for (std::size_t i = 0; i < status.tags.size(); ++i)
                    {
                        if (i != 0) profile << ", ";
                        profile << status.tags[i];
                    }
                }

                return ftxui::vbox({
                    ftxui::text("BLOCKBIT DEDICATED SERVER") | ftxui::bold | ftxui::color(ftxui::Color::Cyan),
                    ftxui::text(status.server_name + " — " + status.server_description)
                        | ftxui::bold,
                    ftxui::text(profile.str()) | ftxui::color(ftxui::Color::Yellow),
                    ftxui::text("Commands use the existing server command handlers. Escape returns to the legacy console.")
                        | ftxui::color(ftxui::Color::GrayLight),
                    ftxui::hbox({
                        ftxui::vbox(std::move(log_lines)) | ftxui::frame | ftxui::border | ftxui::flex,
                        ftxui::vbox(std::move(player_lines)) | ftxui::size(ftxui::WIDTH, ftxui::LESS_THAN, 34)
                            | ftxui::border
                    }) | ftxui::flex,
                    ftxui::hbox({
                        ftxui::text("> ") | ftxui::color(ftxui::Color::Green),
                        input->Render() | ftxui::flex
                    }) | ftxui::border,
                    ftxui::text(footer.str()) | ftxui::color(ftxui::Color::Yellow)
                });
            });

            auto component = ftxui::CatchEvent(renderer, [this, &screen, &exited_by_escape](ftxui::Event event)
            {
                if (event == ftxui::Event::PageUp)
                {
                    log_scroll_from_bottom_ += 10;
                    screen.RequestAnimationFrame();
                    return true;
                }
                if (event == ftxui::Event::PageDown)
                {
                    log_scroll_from_bottom_ = log_scroll_from_bottom_ > 10
                        ? log_scroll_from_bottom_ - 10 : 0;
                    screen.RequestAnimationFrame();
                    return true;
                }
                if (event == ftxui::Event::Escape)
                {
                    exited_by_escape = true;
                    screen.Exit();
                    return true;
                }
                if (event == ftxui::Event::Special(std::string(1, '\x03')))
                {
                    exited_by_escape = true;
                    if (on_interrupt_) on_interrupt_();
                    screen.Exit();
                    return true;
                }
                return event == ftxui::Event::Custom;
            });

            screen.Loop(component);
            if (!exited_by_escape && on_interrupt_) on_interrupt_();
        }
        catch (const std::exception& e)
        {
            std::lock_guard<std::mutex> lock(mutex_);
            error_ = e.what();
            screen_ = nullptr;
            ready_ = true;
        }
        catch (...)
        {
            std::lock_guard<std::mutex> lock(mutex_);
            error_ = "unknown exception in FTXUI event loop";
            screen_ = nullptr;
            ready_ = true;
        }

        {
            std::lock_guard<std::mutex> lock(mutex_);
            screen_ = nullptr;
        }
        model_.setUiOutputThread({});
        running_ = false;
        started_.notify_all();
    });

    std::unique_lock<std::mutex> lock(mutex_);
    started_.wait(lock, [this] { return ready_; });
}

void ServerConsoleUI::stop()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (screen_) screen_->PostEvent(ftxui::Event::Escape);
    }

    if (thread_.joinable()) thread_.join();
    running_ = false;
}

void ServerConsoleUI::requestRefresh()
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (screen_) screen_->PostEvent(ftxui::Event::Custom);
}

std::string ServerConsoleUI::error() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return error_;
}

std::string ServerConsoleUI::takeError()
{
    std::lock_guard<std::mutex> lock(mutex_);
    return std::exchange(error_, {});
}
