#include "../include/DataChannelTransport.hpp"

#include <cerrno>
#include <chrono>
#include <cstring>
#include <iostream>
#include <string>

#include <nlohmann/json.hpp>
#include "../include/NetworkConfig.hpp"
#include <rtc/configuration.hpp>

#ifdef _WIN32

#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")

using Socket = SOCKET;
constexpr Socket BAD_SOCKET = INVALID_SOCKET;
static void closeSocket(Socket s)
{
    if (s != BAD_SOCKET)
        closesocket(s);
}
static void setSocketTimeout(Socket s)
{
    DWORD ms = 20000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char *>(&ms),
               sizeof(ms));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char *>(&ms),
               sizeof(ms));
}

#else

#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <unistd.h>

using Socket = int;

constexpr Socket BAD_SOCKET = -1;
static void closeSocket(Socket s)
{
    if (s != BAD_SOCKET) close(s);
}
static void setSocketTimeout(Socket s)
{
    timeval tv{20, 0};
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

#endif

namespace
{
    bool sendLine(Socket socket, const std::string &value)
    {
        std::string line = value + "\n";

        size_t off = 0;

        while (off < line.size())
        {
            auto n = send(socket, line.data() + off, static_cast<int>(line.size() - off), 0);
            if (n <= 0)
                return false;
            off += static_cast<size_t>(n);
        }
        return true;
    }

    bool recvLine(Socket socket, std::string &out)
    {
        out.clear();

        char c;

        while (out.size() < 2 * 1024 * 1024)
        {
            auto n = recv(socket, &c, 1, 0);
            if (n <= 0)
                return false;
            if (c == '\n')
                return true;
            if (c != '\r')
                out.push_back(c);
        }

        return false;
    }
    std::string waitSdp(const std::shared_ptr<rtc::PeerConnection> &pc, rtc::Description::Type type)
    {
        std::mutex mutex;
        std::condition_variable cv;
        bool ready = false;
        pc->onGatheringStateChange([&](rtc::PeerConnection::GatheringState state)
                                   {
                if (state == rtc::PeerConnection::GatheringState::Complete) {
                    std::lock_guard<std::mutex> lock(mutex);
                    ready = true;
                    cv.notify_all();
                } });
        pc->setLocalDescription(type);
        std::unique_lock<std::mutex> lock(mutex);
        ready = ready || pc->gatheringState() == rtc::PeerConnection::GatheringState::Complete;
        if (!cv.wait_for(lock, std::chrono::seconds(15), [&]
                         { return ready; }))
            throw std::runtime_error("ICE gathering timed out");
        auto description = pc->localDescription();
        if (!description)
            throw std::runtime_error("local SDP unavailable");
        return static_cast<std::string>(*description);
    }
    bool exceedsBufferedLimit(const std::shared_ptr<rtc::DataChannel> &dc,
                              std::size_t incoming, std::size_t limit)
    {
        if (!dc) return true;
        const std::size_t buffered = dc->bufferedAmount();
        if (buffered >= limit) return true;
        return incoming > limit - buffered;
    }
    void onBinary(const std::shared_ptr<rtc::DataChannel> &dc,
                  std::function<void(std::vector<char>)> f)
    {
        dc->onMessage([f = std::move(f)](rtc::message_variant msg)
                      {
                    if (auto *b = std::get_if<rtc::binary>(&msg)) {
                        if (b->size() > BLOCKBIT_MAX_NETWORK_PACKET_BYTES) {
                            std::cerr << "[WebRTC] dropping oversized inbound packet ("
                                      << b->size() << " bytes)\n";
                            return;
                        }
                        std::vector<char> v;
                        v.reserve(b->size());
                        for (auto x : *b)
                        v.push_back(static_cast<char>(x));
                        f(std::move(v));
                    } });
    }
    void resetChannelCallbacks(const std::shared_ptr<rtc::DataChannel> &dc)
    {
        if (!dc)
            return;
        dc->onOpen(nullptr);
        dc->onClosed(nullptr);
        dc->onError(nullptr);
        dc->onMessage(nullptr);
    }
    void resetPeerCallbacks(const std::shared_ptr<rtc::PeerConnection> &pc)
    {
        if (!pc)
            return;
        pc->onStateChange(nullptr);
        pc->onGatheringStateChange(nullptr);
        pc->onLocalDescription(nullptr);
        pc->onLocalCandidate(nullptr);
        pc->onDataChannel(nullptr);
    }
    void resetWebSocketCallbacks(const std::shared_ptr<rtc::WebSocket> &ws)
    {
        if (!ws)
            return;
        ws->onOpen(nullptr);
        ws->onMessage(nullptr);
        ws->onError(nullptr);
        ws->onClosed(nullptr);
    }
    const char *peerStateName(rtc::PeerConnection::State state)
    {
        switch (state)
        {
        case rtc::PeerConnection::State::New:
            return "new";
        case rtc::PeerConnection::State::Connecting:
            return "connecting";
        case rtc::PeerConnection::State::Connected:
            return "connected";
        case rtc::PeerConnection::State::Disconnected:
            return "disconnected";
        case rtc::PeerConnection::State::Failed:
            return "failed";
        case rtc::PeerConnection::State::Closed:
            return "closed";
        }
        return "unknown";
    }
    const char *gatheringStateName(rtc::PeerConnection::GatheringState state)
    {
        switch (state)
        {
        case rtc::PeerConnection::GatheringState::New:
            return "new";
        case rtc::PeerConnection::GatheringState::InProgress:
            return "in-progress";
        case rtc::PeerConnection::GatheringState::Complete:
            return "complete";
        }
        return "unknown";
    }

} // namespace

DataChannelClientTransport::~DataChannelClientTransport() { disconnect(); }
bool DataChannelClientTransport::connect(const std::string &host,
                                         uint16_t port)
{
    disconnect();
    if (port == UINT16_MAX)
    {
        std::lock_guard<std::mutex> l(mutex);
        error = "WebSocket signaling port would overflow";
        return false;
    }
    {
        std::lock_guard<std::mutex> l(mutex);
        connecting = true;
        error.clear();
    }
    try
    {
        auto p = std::make_shared<rtc::PeerConnection>(makeRtcConfigurationFromSettings());
        auto ws = std::make_shared<rtc::WebSocket>();
        p->onStateChange([this](rtc::PeerConnection::State state)
                         {
                        std::cout << "[WebRTC][client] peer state: " << peerStateName(state) << '\n';
                        if (state == rtc::PeerConnection::State::Failed || state == rtc::PeerConnection::State::Closed) {
                            std::lock_guard<std::mutex> l(mutex);
                            connected = false;
                            connecting = false;
                            if (error.empty()) error = "WebRTC peer connection closed";
                        } });
        p->onGatheringStateChange([](rtc::PeerConnection::GatheringState state)
                                  { std::cout << "[WebRTC][client] ICE gathering: " << gatheringStateName(state) << '\n'; });
        p->onLocalDescription([this](const rtc::Description &description)
                              {
                        std::shared_ptr<rtc::WebSocket> socket;
                        std::string target;
                        {
                            std::lock_guard<std::mutex> l(mutex);
                            socket = signaling;
                            target = peer_id;
                        }
                        if (!socket || !socket->isOpen() || target.empty()) {
                            std::cerr << "[WebRTC][client] dropping local " << description.typeString()
                            << " (ws_open=" << (socket && socket->isOpen())
                            << ", peer_id=\"" << target << "\")\n";
                            return;
                        }
                        socket->send(nlohmann::json{{"type", description.typeString()}, {"to", "host"},
                        {"sdp", static_cast<std::string>(description)}}.dump()); });
        p->onLocalCandidate([this](const rtc::Candidate &candidate)
                            {
                        std::shared_ptr<rtc::WebSocket> socket;
                        std::string target;
                        {
                            std::lock_guard<std::mutex> l(mutex);
                            socket = signaling;
                            target = peer_id;
                        }
                        if (!socket || !socket->isOpen() || target.empty()) {
                            std::cerr << "[WebRTC][client] dropping local candidate (ws_open="
                            << (socket && socket->isOpen()) << ", peer_id=\"" << target << "\")\n";
                            return;
                        }
                        std::cout << "[WebRTC][client] local candidate: " << candidate.candidate() << '\n';
                        socket->send(nlohmann::json{{"type", "candidate"}, {"to", "host"},
                            {"candidate", candidate.candidate()}, {"mid", candidate.mid()}}.dump()); });
        p->onDataChannel([this](std::shared_ptr<rtc::DataChannel> dc)
                         {
                            const std::string label = dc->label();
                            std::cout << "[WebRTC][client] received data channel: " << label << '\n';
                            {
                                std::lock_guard<std::mutex> l(mutex);
                                if (label == "blockbit-bulk")
                                    bulk_channel = dc;
                                else if (label == "blockbit-control")
                                    control_channel = dc;
                                else
                                    channel = dc;
                            }
                            dc->onOpen([this, label] {
                                std::cout << "[WebRTC][client] data channel open: " << label << '\n';
                                std::lock_guard<std::mutex> l(mutex);
                                if (channel && control_channel && bulk_channel &&
                                    channel->isOpen() && control_channel->isOpen() &&
                                    bulk_channel->isOpen()) {
                                    connected = true;
                                    connecting = false;
                                    std::cout << "[WebRTC][client] connected (all data channels open)\n";
                                }
                            });
                            dc->onClosed([this, label] {
                                std::cout << "[WebRTC][client] data channel closed: " << label << '\n';
                                std::lock_guard<std::mutex> l(mutex);
                                connected = false;
                                connecting = false;
                                if (error.empty()) error = "WebRTC data channel closed";
                            });
                            onBinary(dc, [this](std::vector<char> b) {
                                if (b.empty())
                                return;
                                auto t = static_cast<PacketType>(static_cast<uint8_t>(b[0]));
                                b.erase(b.begin());
                                std::lock_guard<std::mutex> l(mutex);
                                inbox.push_back({t, std::move(b)});
                            }); });
        {
            std::lock_guard<std::mutex> l(mutex);
            peer = p;
            signaling = ws;
        }
        ws->onOpen([this, ws]
                   {
                            std::cout << "[WebRTC][client] signaling WebSocket open, sending join\n";
                            if (!ws->send(nlohmann::json{{"type", "join"}, {"role", "client"}, {"protocol", 1}}.dump())) {
                                std::lock_guard<std::mutex> l(mutex);
                                connecting = false;
                                error = "Could not send signaling join";
                            } });
        ws->onMessage([this, p](rtc::message_variant value)
                      {
                            const auto* text = std::get_if<std::string>(&value);
                            if (!text) return;
                            try {
                                const nlohmann::json message = nlohmann::json::parse(*text);
                                const std::string type = message.at("type").get<std::string>();
                                if (type == "joined") {
                                    const std::string assigned = message.at("peerId").get<std::string>();
                                    std::cout << "[WebRTC][client] signaling joined as " << assigned << '\n';
                                    std::lock_guard<std::mutex> l(mutex);
                                    peer_id = assigned;
                                } else if (type == "offer" || type == "answer") {
                                    // Auto-negotiation is enabled on the client peer connection, so
                                    // setRemoteDescription(Offer) automatically generates and sets the
                                    // local Answer and transitions signaling state to Stable.
                                    p->setRemoteDescription(rtc::Description(message.at("sdp").get<std::string>(), type));
                                } else if (type == "candidate") {
                                    p->addRemoteCandidate(rtc::Candidate(message.at("candidate").get<std::string>(),
                                    message.value("mid", std::string{})));
                                } else if (type == "error") {
                                    std::lock_guard<std::mutex> l(mutex);
                                    error = message.value("message", std::string("Signaling server error"));
                                    std::cerr << "[WebRTC][client] signaling error: " << error << '\n';
                                    connecting = false;
                                }
                            } catch (const std::exception& e) {
                                std::cerr << "[WebRTC][client] invalid signaling message: " << e.what() << '\n';
                                std::lock_guard<std::mutex> l(mutex);
                                error = std::string("Invalid signaling message: ") + e.what();
                                connecting = false;
                            } });
        ws->onError([this](std::string message)
                    {
                            std::cerr << "[WebRTC][client] signaling WebSocket error: " << message << '\n';
                            std::lock_guard<std::mutex> l(mutex);
                            error = "Signaling WebSocket error: " + message;
                            connecting = false;
                            connected = false; });
        ws->onClosed([this]
                     {
                            std::cout << "[WebRTC][client] signaling WebSocket closed\n";
                            std::lock_guard<std::mutex> l(mutex);
                            if ((connecting || connected) && error.empty()) error = "Signaling WebSocket closed";
                            connecting = false;
                            connected = false; });
        const uint16_t signaling_port = static_cast<uint16_t>(port + 1);
        const std::string url = buildSignalingUrl(host, signaling_port, false);
        std::cout << "[WebRTC][client] connecting signaling to " << url << '\n';
        ws->open(url);
        return true;
    }
    catch (const std::exception &e)
    {
        std::lock_guard<std::mutex> l(mutex);
        connecting = false;
        error = e.what();
        return false;
    }
}
void DataChannelClientTransport::disconnect()
{
    std::shared_ptr<rtc::PeerConnection> p;
    std::shared_ptr<rtc::DataChannel> realtime, control, bulk;
    std::shared_ptr<rtc::WebSocket> ws;
    {
        std::lock_guard<std::mutex> l(mutex);
        connected = false;
        connecting = false;
        p = std::move(peer);
        realtime = std::move(channel);
        control = std::move(control_channel);
        bulk = std::move(bulk_channel);
        ws = std::move(signaling);
        peer_id.clear();
        inbox.clear();
    }
    resetChannelCallbacks(realtime);
    resetChannelCallbacks(control);
    resetChannelCallbacks(bulk);
    resetPeerCallbacks(p);
    resetWebSocketCallbacks(ws);
    if (realtime)
        realtime->close();
    if (control)
        control->close();
    if (bulk)
        bulk->close();
    if (p)
        p->close();
    if (ws)
        ws->close();
}

bool DataChannelClientTransport::send(std::vector<char> buffer)
{
    return send(std::move(buffer), TransportLane::Realtime);
}

bool DataChannelClientTransport::send(std::vector<char> buffer, TransportLane lane)
{
    if (buffer.empty()) return true;
    if (buffer.size() > BLOCKBIT_MAX_NETWORK_PACKET_BYTES)
    {
        std::cerr << "[WebRTC][client] refusing oversized packet (" << buffer.size() << " bytes)\n";
        return false;
    }

    std::shared_ptr<rtc::DataChannel> selected;
    {
        std::lock_guard<std::mutex> l(mutex);
        if (lane == TransportLane::Bulk)
            selected = bulk_channel;
        else if (lane == TransportLane::Control)
            selected = control_channel;
        else
            selected = channel;
    }
    if (!selected || !selected->isOpen()) return false;

    const std::size_t buffered_limit =
        lane == TransportLane::Bulk ? BLOCKBIT_BULK_BUFFER_LIMIT_BYTES :
        lane == TransportLane::Control ? BLOCKBIT_CONTROL_BUFFER_LIMIT_BYTES :
                                        BLOCKBIT_REALTIME_BUFFER_LIMIT_BYTES;
    if (exceedsBufferedLimit(selected, buffer.size(), buffered_limit)) return false;

    try
    {
        return selected->send(reinterpret_cast<const rtc::byte*>(buffer.data()), buffer.size());
    }
    catch (const std::exception& e)
    {
        std::cerr << "[WebRTC][client] send failed: " << e.what() << '\n';
        return false;
    }
}

std::vector<ReceivedPacket> DataChannelClientTransport::poll()
{
    std::lock_guard<std::mutex> l(mutex);
    std::vector<ReceivedPacket> o;
    while (!inbox.empty())
    {
        o.push_back(std::move(inbox.front()));
        inbox.pop_front();
    }
    return o;
}
bool DataChannelClientTransport::isConnected() const
{
    std::lock_guard<std::mutex> l(mutex);
    return connected;
}
bool DataChannelClientTransport::isConnecting() const
{
    std::lock_guard<std::mutex> l(mutex);
    return connecting;
}
void DataChannelServerTransport::start()
{
    if (running)
        return;
    if (port == UINT16_MAX)
    {
        std::cerr << "[WebRTC] WebSocket signaling requires an available port+1\n";
        return;
    }
#ifdef _WIN32
    WSADATA w{};
    const int wsa_result = WSAStartup(MAKEWORD(2, 2), &w);
    if (wsa_result != 0)
    {
        std::cerr << "[WebRTC] Winsock initialization failed: " << wsa_result
                  << '\n';
        return;
    }
#endif
    try
    {
        rtc::WebSocketServer::Configuration ws_config;
        ws_config.port = static_cast<uint16_t>(port + 1);
        websocket_server = std::make_unique<rtc::WebSocketServer>(ws_config);
        websocket_server->onClient([this](std::shared_ptr<rtc::WebSocket> ws)
                                   {
                            if (!running) {
                                ws->close();
                                return;
                            }
                            onSignalSocket(std::move(ws)); });
        auto host_ws = std::make_shared<rtc::WebSocket>();
        host_ws->onOpen([this, host_ws]
                        {
                            if (!running) return;
                            std::cout << "[WebRTC][server] host self-signaling WebSocket open\n";
                            host_ws->send(nlohmann::json{{"type", "join"}, {"role", "host"}, {"protocol", 1}}.dump()); });
        host_ws->onMessage([this, host_ws](rtc::message_variant message)
                           {
                            if (!running) return;
                            if (const auto* text = std::get_if<std::string>(&message))
                            onSignalMessage(host_ws, *text); });
        host_ws->onError([](std::string error)
                         { std::cerr << "[WebRTC][server] host signaling WebSocket error: " << error << '\n'; });
        host_ws->onClosed([this, host_ws]
                          {
                            std::cout << "[WebRTC][server] host signaling WebSocket closed\n";
                            if (!running) return;
                            std::vector<uint32_t> ids;
                            {
                                std::lock_guard<std::mutex> l(mutex);
                                if (host_signaling == host_ws)
                                    host_signaling.reset();
                                host_ready = false;
                                ids.reserve(signal_to_game_id.size());
                                for (const auto &entry : signal_to_game_id)
                                    ids.push_back(entry.second);
                            }
                            for (uint32_t id : ids)
                                closeHostPeer(id);
                          });
        {
            std::lock_guard<std::mutex> l(mutex);
            host_signaling = host_ws;
        }
        running = true;
        host_ws->open("ws://127.0.0.1:" + std::to_string(port + 1) + "/host");
        std::cout << "[WebRTC] WebSocket signaling listening on port " << port + 1 << '\n';
    }
    catch (const std::exception &e)
    {
        running = false;
        websocket_server.reset();
        {
            std::lock_guard<std::mutex> l(mutex);
            host_signaling.reset();
        }
        std::cerr << "[WebRTC] could not start WebSocket signaling on port "
                  << port + 1 << ": " << e.what() << '\n';
#ifdef _WIN32
        WSACleanup();
#endif
        return;
    }

    // Legacy raw-TCP signaling listener (kept for backwards compatibility;
    // failure here does not prevent WebSocket signaling on port+1 from running).
    listener = socket(AF_INET, SOCK_STREAM, 0);
    if (listener == BAD_SOCKET)
    {
        std::cerr << "[WebRTC] legacy TCP signaling socket creation failed\n";
        return;
    }
    int yes = 1;
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR,
               reinterpret_cast<const char *>(&yes), sizeof(yes));
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = htons(port);
    if (bind(listener, reinterpret_cast<sockaddr *>(&a), sizeof(a)) < 0 ||
        listen(listener, 32) < 0)
    {
        std::cerr << "[WebRTC] legacy TCP signaling could not bind port " << port
                  << " (" << std::strerror(errno) << "); WebSocket signaling on port "
                  << port + 1 << " remains active\n";
        closeSocket(listener);
        listener = BAD_SOCKET;
        return;
    }
    std::cout << "[WebRTC] TCP signaling listening on port " << port << '\n';
    accept_thread = std::thread(&DataChannelServerTransport::acceptLoop, this);
}
void DataChannelServerTransport::stop()
{
    if (!running.exchange(false))
        return;
    if (listener != BAD_SOCKET)
    {
#ifndef _WIN32
        shutdown(listener, SHUT_RDWR);
#endif
        closeSocket(listener);
        listener = BAD_SOCKET;
    }
    if (accept_thread.joinable())
        accept_thread.join();
    std::unordered_map<uint32_t, Peer> closing;
    std::unordered_map<std::string, std::shared_ptr<rtc::WebSocket>> closing_sockets;
    std::shared_ptr<rtc::WebSocket> host_ws;
    {
        std::lock_guard<std::mutex> l(mutex);
        closing.swap(peers);
        closing_sockets.swap(signal_sockets);
        host_ws = std::move(host_signaling);
        signal_to_game_id.clear();
        game_to_signal_id.clear();
        host_ready = false;
        inbox.clear();
    }
    if (websocket_server)
    {
        websocket_server->onClient(nullptr);
        websocket_server->stop();
        websocket_server.reset();
    }
    resetWebSocketCallbacks(host_ws);
    if (host_ws)
        host_ws->close();
    for (auto &[id, ws] : closing_sockets)
    {
        (void)id;
        resetWebSocketCallbacks(ws);
        if (ws)
            ws->close();
    }
    for (auto &[id, p] : closing)
    {
        (void)id;
        resetChannelCallbacks(p.realtime);
        resetChannelCallbacks(p.control);
        resetChannelCallbacks(p.bulk);
        resetPeerCallbacks(p.pc);
        if (p.realtime)
            p.realtime->close();
        if (p.control)
            p.control->close();
        if (p.bulk)
            p.bulk->close();
        if (p.pc)
            p.pc->close();
    }
#ifdef _WIN32
    WSACleanup();
#endif
}
void DataChannelServerTransport::acceptLoop()
{
    while (running)
    {
        fd_set set;
        FD_ZERO(&set);
        FD_SET(listener, &set);
        timeval timeout{0, 200000};
        int ready = select(static_cast<int>(listener + 1), &set, nullptr, nullptr,
                           &timeout);
        if (ready <= 0)
            continue;
        sockaddr_storage addr{};
#ifdef _WIN32
        int len = sizeof(addr);
#else
        socklen_t len = sizeof(addr);
#endif
        Socket s = accept(listener, reinterpret_cast<sockaddr *>(&addr), &len);
        if (s == BAD_SOCKET)
        {
            if (!running)
                break;
            continue;
        }
        setSocketTimeout(s);
        signalClient(static_cast<std::intptr_t>(s));
    }
}
void DataChannelServerTransport::signalClient(std::intptr_t raw)
{
    Socket s = static_cast<Socket>(raw);
    uint32_t id = next_id++;
    try
    {
        rtc::Configuration config = makeRtcConfigurationFromSettings();
        config.disableAutoNegotiation = true;
        auto pc = std::make_shared<rtc::PeerConnection>(config);
        rtc::DataChannelInit realtime_init;
        realtime_init.reliability.unordered = true;
        realtime_init.reliability.maxRetransmits = 0;
        auto realtime = pc->createDataChannel("blockbit-realtime", realtime_init);
        rtc::DataChannelInit control_init;
        auto control = pc->createDataChannel("blockbit-control", control_init);
        rtc::DataChannelInit bulk_init;
        auto bulk = pc->createDataChannel("blockbit-bulk", bulk_init);
        {
            std::lock_guard<std::mutex> l(mutex);
            peers[id] = {pc, realtime, control, bulk};
        }
        pc->onStateChange([this, id](rtc::PeerConnection::State st)
                          {
                                if (st == rtc::PeerConnection::State::Failed ||
                                    st == rtc::PeerConnection::State::Closed) {
                                        std::lock_guard<std::mutex> l(mutex);
                                        peers.erase(id);
                                    } });
        auto on_packet = [this, id](std::vector<char> b)
        {
            if (b.empty())
                return;
            auto t = static_cast<PacketType>(static_cast<uint8_t>(b[0]));
            b.erase(b.begin());
            std::lock_guard<std::mutex> l(mutex);
            if (peers.count(id))
                inbox.push_back({id, t, std::move(b)});
        };
        onBinary(realtime, on_packet);
        onBinary(control, on_packet);
        onBinary(bulk, on_packet);
        auto offer = waitSdp(pc, rtc::Description::Type::Offer);
        if (!sendLine(s, nlohmann::json{{"sdp", offer}}.dump()))
            throw std::runtime_error("offer send failed");
        std::string line;
        if (!recvLine(s, line))
            throw std::runtime_error("answer missing");
        nlohmann::json answer;
        try
        {
            answer = nlohmann::json::parse(line);
        }
        catch (const nlohmann::json::parse_error &e)
        {
            throw std::runtime_error(std::string("invalid signaling answer JSON: ") +
                                     e.what());
        }
        if (!answer.is_object() || !answer.contains("sdp") ||
            !answer["sdp"].is_string())
            throw std::runtime_error("signaling answer JSON must contain string sdp");
        pc->setRemoteDescription(
            rtc::Description(answer.at("sdp").get<std::string>(), "answer"));
        closeSocket(s);
    }
    catch (const std::exception &e)
    {
        closeSocket(s);
        std::cerr << "[WebRTC] signaling failed: " << e.what() << '\n';
        Peer failed;
        {
            std::lock_guard<std::mutex> l(mutex);
            auto it = peers.find(id);
            if (it != peers.end())
            {
                failed = std::move(it->second);
                peers.erase(it);
            }
        }
        if (failed.pc)
            failed.pc->close();
    }
}
void DataChannelServerTransport::onSignalSocket(std::shared_ptr<rtc::WebSocket> socket)
{
    socket->onMessage([this, socket](rtc::message_variant message)
                      {
                                    if (!running) return;
                                    if (const auto* text = std::get_if<std::string>(&message))
                                    onSignalMessage(socket, *text); });
    socket->onClosed([this, socket]
                     {
                                    if (!running) return;
                                    std::string peer_id;
                                    uint32_t game_id = 0;
                                    bool was_host = false;
                                    {
                                        std::lock_guard<std::mutex> l(mutex);
                                        was_host = (socket == host_signaling);
                                        if (was_host) {
                                            host_ready = false;
                                            signal_sockets.erase("host");
                                        } else {
                                            for (auto it = signal_sockets.begin(); it != signal_sockets.end(); ++it) {
                                                if (it->second == socket) {
                                                    peer_id = it->first;
                                                    signal_sockets.erase(it);
                                                    auto id_it = signal_to_game_id.find(peer_id);
                                                    if (id_it != signal_to_game_id.end()) {
                                                        game_id = id_it->second;
                                                        signal_to_game_id.erase(id_it);
                                                        game_to_signal_id.erase(game_id);
                                                    }
                                                    break;
                                                }
                                            }
                                        }
                                    }
                                    if (was_host) {
                                        std::cout << "[WebRTC][server] host signaling socket disconnected\n";
                                        std::vector<uint32_t> ids;
                                        {
                                            std::lock_guard<std::mutex> l(mutex);
                                            ids.reserve(signal_to_game_id.size());
                                            for (const auto& entry : signal_to_game_id) ids.push_back(entry.second);
                                        }
                                        for (uint32_t id : ids) closeHostPeer(id);
                                    } else if (!peer_id.empty()) {
                                        std::cout << "[WebRTC][server] client signaling disconnected: " << peer_id << '\n';
                                        closeHostPeer(game_id);
                                        sendSignal("host", nlohmann::json{{"type", "leave"}, {"peerId", peer_id}}.dump());
                                    } });
}

void DataChannelServerTransport::onSignalMessage(
    const std::shared_ptr<rtc::WebSocket> &socket, const std::string &text)
{
    if (!running)
        return;
    try
    {
        nlohmann::json message = nlohmann::json::parse(text);
        const std::string type = message.at("type").get<std::string>();
        const bool is_host = (socket == host_signaling);
        if (is_host && type == "peer_joined")
        {
            const std::string peer_id = message.at("peerId").get<std::string>();
            uint32_t id = 0;
            {
                std::lock_guard<std::mutex> l(mutex);
                auto it = signal_to_game_id.find(peer_id);
                if (it != signal_to_game_id.end())
                    id = it->second;
            }
            if (id)
                createHostPeer(id);
            return;
        }
        if (is_host && type == "leave")
        {
            const std::string peer_id = message.at("peerId").get<std::string>();
            uint32_t id = 0;
            {
                std::lock_guard<std::mutex> l(mutex);
                auto it = signal_to_game_id.find(peer_id);
                if (it != signal_to_game_id.end())
                    id = it->second;
            }
            if (id)
                closeHostPeer(id);
            return;
        }
        if (type == "join")
        {
            if (message.value("protocol", 0) != 1)
            {
                socket->send(nlohmann::json{{"type", "error"}, {"message", "Unsupported signaling protocol"}}.dump());
                socket->close();
                return;
            }
            const std::string role = message.value("role", std::string{});
            if (is_host && role == "host")
            {
                {
                    std::lock_guard<std::mutex> l(mutex);
                    signal_sockets["host"] = socket;
                    host_ready = true;
                }
                std::cout << "[WebRTC][server] host signaling registered\n";
                socket->send(nlohmann::json{{"type", "joined"}, {"peerId", "host"}}.dump());
                return;
            }
            if (!is_host && role == "client")
            {
                uint32_t id = 0;
                std::string peer_id;
                bool ready = false;
                {
                    std::lock_guard<std::mutex> l(mutex);
                    ready = host_ready;
                    if (ready)
                    {
                        id = next_id++;
                        peer_id = "client-" + std::to_string(id);
                        signal_sockets[peer_id] = socket;
                        signal_to_game_id[peer_id] = id;
                        game_to_signal_id[id] = peer_id;
                    }
                }
                if (!ready)
                {
                    std::cerr << "[WebRTC][server] rejected client join: host not ready\n";
                    socket->send(nlohmann::json{{"type", "error"}, {"message", "Game host is not ready"}}.dump());
                    socket->close();
                    return;
                }
                std::cout << "[WebRTC][server] client joined signaling as " << peer_id << '\n';
                socket->send(nlohmann::json{{"type", "joined"}, {"peerId", peer_id}, {"hostPeerId", "host"}}.dump());
                sendSignal("host", nlohmann::json{{"type", "peer_joined"}, {"peerId", peer_id}}.dump());
                return;
            }
            socket->send(nlohmann::json{{"type", "error"}, {"message", "Invalid signaling role"}}.dump());
            socket->close();
            return;
        }

        std::string from;
        std::string to;
        std::shared_ptr<rtc::PeerConnection> pc;
        std::shared_ptr<rtc::WebSocket> destination_socket;
        {
            std::lock_guard<std::mutex> l(mutex);
            if (is_host)
            {
                from = "host";
            }
            else
            {
                for (const auto &[id, ws] : signal_sockets)
                {
                    if (ws == socket)
                    {
                        from = id;
                        break;
                    }
                }
            }
            to = message.value("to", std::string{});
            if (from.empty() || to.empty() || from == to)
                return;
            message["from"] = from;
            auto destination = signal_sockets.find(to);
            if (destination == signal_sockets.end())
                return;
            destination_socket = destination->second;
            if ((type == "answer" || type == "candidate") && to == "host")
            {
                auto id = signal_to_game_id.find(from);
                if (id != signal_to_game_id.end())
                {
                    auto peer = peers.find(id->second);
                    if (peer != peers.end())
                        pc = peer->second.pc;
                }
            }
            else if (type == "offer" || type == "answer" || type == "candidate")
            {
                // Send after releasing the signaling map lock so a close callback
                // cannot re-enter this handler while it is held.
            }
        }
        if (destination_socket && !(to == "host" && pc) &&
            (type == "offer" || type == "answer" || type == "candidate"))
            destination_socket->send(message.dump());
        if (!pc)
            return;
        if (type == "answer")
            pc->setRemoteDescription(rtc::Description(message.at("sdp").get<std::string>(), "answer"));
        else if (type == "candidate")
            pc->addRemoteCandidate(rtc::Candidate(message.at("candidate").get<std::string>(),
                                                  message.value("mid", std::string{})));
    }
    catch (const std::exception &e)
    {
        std::cerr << "[WebRTC] invalid signaling message: " << e.what() << '\n';
    }
}

void DataChannelServerTransport::sendSignal(const std::string &to, const std::string &text)
{
    if (!running)
        return;
    std::shared_ptr<rtc::WebSocket> destination;
    try
    {
        nlohmann::json message = nlohmann::json::parse(text);
        {
            std::lock_guard<std::mutex> l(mutex);
            auto it = signal_sockets.find(to);
            if (it == signal_sockets.end())
            {
                std::cerr << "[WebRTC][server] signaling destination not found: " << to << '\n';
                return;
            }
            destination = it->second;
        }
        if (!destination->isOpen())
        {
            std::cerr << "[WebRTC][server] signaling destination closed: " << to << '\n';
            return;
        }
        nlohmann::json routed = message;
        routed["to"] = to;
        routed["from"] = "host";
        destination->send(routed.dump());
    }
    catch (const std::exception &e)
    {
        std::cerr << "[WebRTC] signaling send failed: " << e.what() << '\n';
    }
}

void DataChannelServerTransport::createHostPeer(uint32_t id)
{
    std::string peer_id;
    {
        std::lock_guard<std::mutex> l(mutex);
        auto it = game_to_signal_id.find(id);
        if (it == game_to_signal_id.end() || peers.count(id))
            return;
        peer_id = it->second;
    }
    try
    {
        rtc::Configuration config = makeRtcConfigurationFromSettings();
#ifndef __EMSCRIPTEN__
        config.disableAutoNegotiation = true;
#endif
        auto pc = std::make_shared<rtc::PeerConnection>(config);
        pc->onLocalDescription([this, peer_id](const rtc::Description &description)
                               {
                                            nlohmann::json message{{"type", description.typeString()}, {"to", peer_id},
                                            {"sdp", static_cast<std::string>(description)}};
                                            sendSignal(peer_id, message.dump()); });
        pc->onLocalCandidate([this, peer_id](const rtc::Candidate &candidate)
                             {
                                            std::cout << "[WebRTC][server] local candidate for " << peer_id << ": "
                                            << candidate.candidate() << '\n';
                                            nlohmann::json message{{"type", "candidate"}, {"to", peer_id},
                                            {"candidate", candidate.candidate()}, {"mid", candidate.mid()}};
                                            sendSignal(peer_id, message.dump()); });
        pc->onStateChange([this, id](rtc::PeerConnection::State state)
                          {
                                            std::cout << "[WebRTC][server] peer " << id << " state: " << peerStateName(state) << '\n';
                                            if (state == rtc::PeerConnection::State::Failed || state == rtc::PeerConnection::State::Closed)
                                            closeHostPeer(id); });
        pc->onGatheringStateChange([id](rtc::PeerConnection::GatheringState state)
                                   { std::cout << "[WebRTC][server] peer " << id << " ICE gathering: "
                                               << gatheringStateName(state) << '\n'; });
        rtc::DataChannelInit realtime_init;
        realtime_init.reliability.unordered = true;
        realtime_init.reliability.maxRetransmits = 0;
        auto realtime = pc->createDataChannel("blockbit-realtime", realtime_init);
        rtc::DataChannelInit control_init;
        auto control = pc->createDataChannel("blockbit-control", control_init);
        auto bulk = pc->createDataChannel("blockbit-bulk");
        auto on_packet = [this, id](std::vector<char> bytes)
        {
            if (bytes.empty())
                return;
            const auto type = static_cast<PacketType>(static_cast<uint8_t>(bytes.front()));
            bytes.erase(bytes.begin());
            std::lock_guard<std::mutex> l(mutex);
            if (peers.count(id))
                inbox.push_back({id, type, std::move(bytes)});
        };
        onBinary(realtime, on_packet);
        onBinary(control, on_packet);
        onBinary(bulk, on_packet);
        {
            std::lock_guard<std::mutex> l(mutex);
            peers[id] = {pc, realtime, control, bulk};
        }
#ifndef __EMSCRIPTEN__
        pc->setLocalDescription(rtc::Description::Type::Offer);
#endif
    }
    catch (const std::exception &e)
    {
        std::cerr << "[WebRTC] peer setup failed: " << e.what() << '\n';
        closeHostPeer(id);
    }
}

void DataChannelServerTransport::closeHostPeer(uint32_t id)
{
    Peer peer;
    {
        std::lock_guard<std::mutex> l(mutex);
        auto it = peers.find(id);
        if (it == peers.end())
            return;
        peer = std::move(it->second);
        peers.erase(it);
    }
    resetChannelCallbacks(peer.realtime);
    resetChannelCallbacks(peer.control);
    resetChannelCallbacks(peer.bulk);
    resetPeerCallbacks(peer.pc);
    if (peer.realtime)
        peer.realtime->close();
    if (peer.control)
        peer.control->close();
    if (peer.bulk)
        peer.bulk->close();
    if (peer.pc)
        peer.pc->close();
}
bool DataChannelServerTransport::send(uint32_t id, std::vector<char> b)
{
    return send(id, std::move(b), TransportLane::Realtime);
}
bool DataChannelServerTransport::send(uint32_t id, std::vector<char> b,
                                      TransportLane lane)
{
    if (b.empty()) return true;
    if (b.size() > BLOCKBIT_MAX_NETWORK_PACKET_BYTES)
    {
        std::cerr << "[WebRTC][server] refusing oversized packet to client "
                  << id << " (" << b.size() << " bytes)\n";
        return false;
    }

    std::shared_ptr<rtc::DataChannel> c;
    {
        std::lock_guard<std::mutex> l(mutex);
        auto i = peers.find(id);
        if (i != peers.end())
        {
            if (lane == TransportLane::Bulk)
                c = i->second.bulk;
            else if (lane == TransportLane::Control)
                c = i->second.control;
            else
                c = i->second.realtime;
        }
    }
    if (!c || !c->isOpen()) return false;

    const std::size_t buffered_limit =
        lane == TransportLane::Bulk ? BLOCKBIT_BULK_BUFFER_LIMIT_BYTES :
        lane == TransportLane::Control ? BLOCKBIT_CONTROL_BUFFER_LIMIT_BYTES :
                                        BLOCKBIT_REALTIME_BUFFER_LIMIT_BYTES;
    // Realtime snapshots are sent at the server tick rate on an unreliable
    // channel. If a remote peer's SCTP send queue backs up, drop stale
    // snapshots instead of letting libdatachannel's send queue grow unbounded.
    if (exceedsBufferedLimit(c, b.size(), buffered_limit))
        return false;

    try
    {
        return c->send(reinterpret_cast<const rtc::byte *>(b.data()), b.size());
    }
    catch (const std::exception& e)
    {
        std::cerr << "[WebRTC][server] send to client " << id
                  << " failed: " << e.what() << '\n';
        return false;
    }
}
bool DataChannelServerTransport::broadcast(const std::vector<char> &b)
{
    return broadcast(b, TransportLane::Realtime);
}
bool DataChannelServerTransport::broadcast(const std::vector<char> &b,
                                           TransportLane lane)
{
    bool any = false;
    for (auto id : clientIds())
    {
        if (send(id, b, lane)) any = true;
    }
    return any;
}
bool DataChannelServerTransport::broadcastExcept(uint32_t except,
                                                 const std::vector<char> &b)
{
    return broadcastExcept(except, b, TransportLane::Realtime);
}
bool DataChannelServerTransport::broadcastExcept(uint32_t except,
                                                 const std::vector<char> &b,
                                                 TransportLane lane)
{
    bool any = false;
    for (auto id : clientIds())
        if (id != except && send(id, b, lane)) any = true;
    return any;
}
void DataChannelServerTransport::disconnect(uint32_t id)
{
    Peer p;
    std::shared_ptr<rtc::WebSocket> signal_socket;
    std::string peer_id;
    {
        std::lock_guard<std::mutex> l(mutex);
        auto i = peers.find(id);
        if (i != peers.end())
        {
            p = std::move(i->second);
            peers.erase(i);
        }
        auto signal_id = game_to_signal_id.find(id);
        if (signal_id != game_to_signal_id.end())
        {
            peer_id = signal_id->second;
            game_to_signal_id.erase(signal_id);
            signal_to_game_id.erase(peer_id);
            auto socket_it = signal_sockets.find(peer_id);
            if (socket_it != signal_sockets.end())
            {
                signal_socket = socket_it->second;
                signal_sockets.erase(socket_it);
            }
        }
    }
    if (signal_socket)
    {
        resetWebSocketCallbacks(signal_socket);
        signal_socket->close();
    }
    resetChannelCallbacks(p.realtime);
    resetChannelCallbacks(p.control);
    resetChannelCallbacks(p.bulk);
    resetPeerCallbacks(p.pc);
    if (p.realtime)
        p.realtime->close();
    if (p.control)
        p.control->close();
    if (p.bulk)
        p.bulk->close();
    if (p.pc)
        p.pc->close();
}
std::vector<uint32_t> DataChannelServerTransport::clientIds()
{
    std::lock_guard<std::mutex> l(mutex);
    std::vector<uint32_t> o;
    for (auto &[id, p] : peers)
        if (p.realtime && p.control && p.bulk &&
            p.realtime->isOpen() && p.control->isOpen() && p.bulk->isOpen())
            o.push_back(id);
    return o;
}
std::vector<IncomingPacket> DataChannelServerTransport::poll()
{
    std::lock_guard<std::mutex> l(mutex);
    std::vector<IncomingPacket> o;
    while (!inbox.empty())
    {
        o.push_back(std::move(inbox.front()));
        inbox.pop_front();
    }
    return o;
}
