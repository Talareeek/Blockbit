#ifndef SERVER_CONSOLE_MODEL_HPP
#define SERVER_CONSOLE_MODEL_HPP

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <queue>
#include <streambuf>
#include <string>
#include <thread>
#include <vector>

enum class ServerConsoleLogLevel
{
    Info,
    Warning,
    Error,
    Command,
    Chat
};

enum class ServerConsoleLogSource
{
    System,
    Player,
    Admin
};

struct ServerConsoleLogEntry
{
    std::chrono::system_clock::time_point time;
    ServerConsoleLogLevel level = ServerConsoleLogLevel::Info;
    ServerConsoleLogSource source = ServerConsoleLogSource::System;
    std::string text;
};

struct ServerConsoleStatus
{
    std::string server_name;
    std::string server_description;
    std::vector<std::string> tags;
    std::string world_name;
    uint16_t port = 0;
    uint16_t tick_rate = 0;
    double tps = 0.0;
    std::chrono::seconds uptime{0};
    std::size_t players = 0;
    std::size_t max_players = 0;
    std::vector<std::string> player_names;
};

class ServerConsoleModel
{
public:
    void addLog(std::string text, bool is_error_stream = false);
    void addLog(ServerConsoleLogEntry entry);
    std::vector<ServerConsoleLogEntry> logs() const;
    void setStatus(ServerConsoleStatus status);
    ServerConsoleStatus status() const;
    void setUiOutputThread(std::thread::id thread_id);
    bool isUiOutputThread() const;

    void submitCommand(std::string command);
    std::vector<std::string> takeCommands();

private:
    mutable std::mutex mutex_;
    std::deque<ServerConsoleLogEntry> logs_;
    std::queue<std::string> commands_;
    ServerConsoleStatus status_;
    std::thread::id ui_output_thread_;
};

class ServerConsoleRedirect
{
public:
    explicit ServerConsoleRedirect(ServerConsoleModel& model);
    ~ServerConsoleRedirect();

    ServerConsoleRedirect(const ServerConsoleRedirect&) = delete;
    ServerConsoleRedirect& operator=(const ServerConsoleRedirect&) = delete;

    void restore();

private:
    std::streambuf* previous_out_ = nullptr;
    std::streambuf* previous_err_ = nullptr;
    std::unique_ptr<std::streambuf> out_buffer_;
    std::unique_ptr<std::streambuf> err_buffer_;
};

#endif // SERVER_CONSOLE_MODEL_HPP
