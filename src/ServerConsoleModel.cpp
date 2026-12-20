#include "../include/ServerConsoleModel.hpp"

#include <iostream>
#include <cctype>
#include <utility>

namespace
{
    constexpr std::size_t MAX_LOG_ENTRIES = 2000;

    std::string stripAnsi(std::string text)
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

    std::string lowercase(std::string text)
    {
        for (char& ch : text)
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        return text;
    }

    class ModelStreamBuffer : public std::streambuf
    {
    public:
        ModelStreamBuffer(ServerConsoleModel& model,
                          std::streambuf* passthrough,
                          bool error_stream)
            : model_(model), passthrough_(passthrough), error_stream_(error_stream) {}

        void flushPending()
        {
            std::lock_guard<std::mutex> lock(mutex_);
            emitLine();
        }

    protected:
        int_type overflow(int_type value) override
        {
            if (traits_type::eq_int_type(value, traits_type::eof()))
                return traits_type::not_eof(value);
            if (model_.isUiOutputThread())
                return passthrough_ ? passthrough_->sputc(traits_type::to_char_type(value)) : value;
            append(static_cast<char>(value));
            return value;
        }

        std::streamsize xsputn(const char* data, std::streamsize size) override
        {
            if (model_.isUiOutputThread())
                return passthrough_ ? passthrough_->sputn(data, size) : size;
            for (std::streamsize i = 0; i < size; ++i) append(data[i]);
            return size;
        }

        int sync() override
        {
            return model_.isUiOutputThread() && passthrough_ ? passthrough_->pubsync() : 0;
        }

    private:
        void append(char value)
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (value == '\n')
            {
                emitLine();
            }
            else if (value != '\r')
            {
                pending_.push_back(value);
            }
        }

        void emitLine()
        {
            std::string text = stripAnsi(std::move(pending_));
            pending_.clear();
            if (text.empty()) return;

            const std::string lowered = lowercase(text);
            ServerConsoleLogEntry entry;
            entry.time = std::chrono::system_clock::now();
            entry.text = std::move(text);
            if (error_stream_ || lowered.find("fatal") != std::string::npos
                || lowered.find("exception") != std::string::npos
                || lowered.find(" failed") != std::string::npos)
                entry.level = ServerConsoleLogLevel::Error;
            else if (lowered.find("warn") != std::string::npos
                     || lowered.find("rejected") != std::string::npos)
                entry.level = ServerConsoleLogLevel::Warning;

            if (lowered.find("[chat]") != std::string::npos)
            {
                entry.level = ServerConsoleLogLevel::Chat;
                entry.source = ServerConsoleLogSource::Player;
            }
            else if (lowered.find(" admin ") != std::string::npos
                     || lowered.find("operator") != std::string::npos)
            {
                entry.source = ServerConsoleLogSource::Admin;
            }
            else if (lowered.find("ran command") != std::string::npos)
            {
                entry.level = ServerConsoleLogLevel::Command;
                entry.source = ServerConsoleLogSource::Player;
            }

            model_.addLog(std::move(entry));
        }

        ServerConsoleModel& model_;
        std::streambuf* passthrough_;
        bool error_stream_;
        std::mutex mutex_;
        std::string pending_;
    };
}

void ServerConsoleModel::addLog(std::string text, bool is_error_stream)
{
    ServerConsoleLogEntry entry;
    entry.time = std::chrono::system_clock::now();
    entry.level = is_error_stream ? ServerConsoleLogLevel::Error : ServerConsoleLogLevel::Info;
    entry.text = stripAnsi(std::move(text));
    addLog(std::move(entry));
}

void ServerConsoleModel::addLog(ServerConsoleLogEntry entry)
{
    std::lock_guard<std::mutex> lock(mutex_);
    logs_.push_back(std::move(entry));
    while (logs_.size() > MAX_LOG_ENTRIES) logs_.pop_front();
}

std::vector<ServerConsoleLogEntry> ServerConsoleModel::logs() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return {logs_.begin(), logs_.end()};
}

void ServerConsoleModel::setStatus(ServerConsoleStatus status)
{
    std::lock_guard<std::mutex> lock(mutex_);
    status_ = std::move(status);
}

ServerConsoleStatus ServerConsoleModel::status() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return status_;
}

void ServerConsoleModel::setUiOutputThread(std::thread::id thread_id)
{
    std::lock_guard<std::mutex> lock(mutex_);
    ui_output_thread_ = thread_id;
}

bool ServerConsoleModel::isUiOutputThread() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return ui_output_thread_ == std::this_thread::get_id();
}

void ServerConsoleModel::submitCommand(std::string command)
{
    std::lock_guard<std::mutex> lock(mutex_);
    commands_.push(std::move(command));
}

std::vector<std::string> ServerConsoleModel::takeCommands()
{
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::string> out;
    out.reserve(commands_.size());
    while (!commands_.empty())
    {
        out.push_back(std::move(commands_.front()));
        commands_.pop();
    }
    return out;
}

ServerConsoleRedirect::ServerConsoleRedirect(ServerConsoleModel& model)
{
    std::cout.flush();
    std::cerr.flush();
    previous_out_ = std::cout.rdbuf();
    previous_err_ = std::cerr.rdbuf();
    out_buffer_ = std::make_unique<ModelStreamBuffer>(model, previous_out_, false);
    err_buffer_ = std::make_unique<ModelStreamBuffer>(model, previous_err_, true);
    std::cout.rdbuf(out_buffer_.get());
    std::cerr.rdbuf(err_buffer_.get());
}

ServerConsoleRedirect::~ServerConsoleRedirect()
{
    restore();
}

void ServerConsoleRedirect::restore()
{
    if (!previous_out_ && !previous_err_) return;

    std::cout.flush();
    std::cerr.flush();
    auto* out = static_cast<ModelStreamBuffer*>(out_buffer_.get());
    auto* err = static_cast<ModelStreamBuffer*>(err_buffer_.get());
    if (out) out->flushPending();
    if (err) err->flushPending();
    if (previous_out_) std::cout.rdbuf(previous_out_);
    if (previous_err_) std::cerr.rdbuf(previous_err_);
    previous_out_ = nullptr;
    previous_err_ = nullptr;
    out_buffer_.reset();
    err_buffer_.reset();
}
