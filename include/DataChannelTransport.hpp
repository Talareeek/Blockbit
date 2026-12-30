#ifndef DATA_CHANNEL_TRANSPORT_HPP
#define DATA_CHANNEL_TRANSPORT_HPP

#include "ClientTransport.hpp"
#include "ServerTransport.hpp"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <rtc/peerconnection.hpp>
#include <rtc/websocket.hpp>

#ifdef __EMSCRIPTEN__
#include <deque>
#include <mutex>
#else

#include <rtc/websocketserver.hpp>
#include <thread>
#include <unordered_map>
#endif

class DataChannelClientTransport final : public ClientTransport
{
    mutable std::mutex mutex;
    std::deque<ReceivedPacket> inbox;

    std::string error;

    std::shared_ptr<rtc::PeerConnection> peer;

    std::shared_ptr<rtc::DataChannel> channel;
    std::shared_ptr<rtc::DataChannel> control_channel;
    std::shared_ptr<rtc::DataChannel> bulk_channel;

    std::shared_ptr<rtc::WebSocket> signaling;
    std::string peer_id;

    bool connected = false;
    bool connecting = false;

public:

    ~DataChannelClientTransport() override;

    bool connect(const std::string &, uint16_t) override;
    void disconnect() override;

    bool send(std::vector<char>) override;
    bool send(std::vector<char>, TransportLane lane) override;

    std::vector<ReceivedPacket> poll() override;
    bool isConnected() const override;
    bool isConnecting() const override;
    const std::string &getLastError() const override { return error; }
};

class DataChannelServerTransport final : public ServerTransport
{

#ifdef __EMSCRIPTEN__

    uint16_t port;
    bool running = false;

#else

    struct Peer {
    std::shared_ptr<rtc::PeerConnection> pc;
    std::shared_ptr<rtc::DataChannel> realtime;
    std::shared_ptr<rtc::DataChannel> control;
    std::shared_ptr<rtc::DataChannel> bulk;
    };
    uint16_t port;
    std::atomic<bool> running{false};
    int listener = -1;
    std::thread accept_thread;
    std::atomic<uint32_t> next_id{100};
    mutable std::mutex mutex;
    std::unordered_map<uint32_t, Peer> peers;
    std::deque<IncomingPacket> inbox;
    std::unique_ptr<rtc::WebSocketServer> websocket_server;
    std::shared_ptr<rtc::WebSocket> host_signaling;
    std::unordered_map<std::string, std::shared_ptr<rtc::WebSocket>> signal_sockets;
    std::unordered_map<std::string, uint32_t> signal_to_game_id;
    std::unordered_map<uint32_t, std::string> game_to_signal_id;
    bool host_ready = false;
    void acceptLoop();
    void signalClient(std::intptr_t socket);
    void onSignalSocket(std::shared_ptr<rtc::WebSocket> socket);
    void onSignalMessage(const std::shared_ptr<rtc::WebSocket>& socket, const std::string& text);
    void createHostPeer(uint32_t id);
    void sendSignal(const std::string& to, const std::string& message);
    void closeHostPeer(uint32_t id);

#endif

public:

    explicit DataChannelServerTransport(uint16_t p) : port(p) {}
    ~DataChannelServerTransport() override { stop(); }
    void start() override;
    void stop() override;
    std::vector<IncomingPacket> poll() override;
    bool send(uint32_t, std::vector<char>) override;
    bool send(uint32_t, std::vector<char>, TransportLane) override;
    bool broadcast(const std::vector<char> &) override;
    bool broadcast(const std::vector<char> &, TransportLane) override;
    bool broadcastExcept(uint32_t, const std::vector<char> &) override;
    bool broadcastExcept(uint32_t, const std::vector<char> &, TransportLane) override;
    void disconnect(uint32_t) override;
    std::vector<uint32_t> clientIds() override;
    bool isRunning() const override { return running; }
};

#endif // DATA_CHANNEL_TRANSPORT_HPP