#ifndef SERVER_CONSOLE_UI_HPP
#define SERVER_CONSOLE_UI_HPP

#include "ServerConsoleModel.hpp"

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace ftxui
{
    class ScreenInteractive;
}

class ServerConsoleUI
{
public:
    ServerConsoleUI(ServerConsoleModel& model, std::function<void()> on_interrupt);
    ~ServerConsoleUI();

    ServerConsoleUI(const ServerConsoleUI&) = delete;
    ServerConsoleUI& operator=(const ServerConsoleUI&) = delete;

    void start();
    void stop();
    void requestRefresh();

    bool isRunning() const noexcept { return running_.load(); }
    std::string error() const;
    std::string takeError();

private:
    ServerConsoleModel& model_;
    std::function<void()> on_interrupt_;
    std::atomic_bool running_{false};
    mutable std::mutex mutex_;
    std::condition_variable started_;
    ftxui::ScreenInteractive* screen_ = nullptr;
    bool ready_ = false;
    std::string error_;
    std::string input_text_;
    std::string history_draft_;
    std::vector<std::string> command_history_;
    int history_index_ = -1;
    std::size_t log_scroll_from_bottom_ = 0;
    std::thread thread_;
};

#endif // SERVER_CONSOLE_UI_HPP
