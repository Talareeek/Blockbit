#include "../include/DataChannelTransport.hpp"
#include <chrono>
#include <cstring>
#include <iostream>
#include <nlohmann/json.hpp>
#include <rtc/configuration.hpp>
#include <string>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
using Socket = SOCKET;
constexpr Socket BAD_SOCKET = INVALID_SOCKET;
static void closeSocket(Socket s) {
  if (s != BAD_SOCKET)
    closesocket(s);
}
static void setSocketTimeout(Socket s) {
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
static void closeSocket(Socket s) {
  if (s != BAD_SOCKET)
    close(s);
}
static void setSocketTimeout(Socket s) {
  timeval tv{20, 0};
  setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}
#endif
using Json = nlohmann::json;
namespace {
bool sendLine(Socket s, const std::string &value) {
  std::string line = value + "\n";
  size_t off = 0;
  while (off < line.size()) {
    auto n = send(s, line.data() + off, static_cast<int>(line.size() - off), 0);
    if (n <= 0)
      return false;
    off += static_cast<size_t>(n);
  }
  return true;
}
bool recvLine(Socket s, std::string &out) {
  out.clear();
  char c;
  while (out.size() < 2 * 1024 * 1024) {
    auto n = recv(s, &c, 1, 0);
    if (n <= 0)
      return false;
    if (c == '\n')
      return true;
    if (c != '\r')
      out.push_back(c);
  }
  return false;
}
std::string waitSdp(const std::shared_ptr<rtc::PeerConnection>& pc,
                    rtc::Description::Type type) {
  std::mutex mutex;
  std::condition_variable cv;
  bool ready = false;
  pc->onGatheringStateChange([&](rtc::PeerConnection::GatheringState state) {
    if (state == rtc::PeerConnection::GatheringState::Complete) {
      std::lock_guard<std::mutex> lock(mutex);
      ready = true;
      cv.notify_all();
    }
  });
  pc->setLocalDescription(type);
  std::unique_lock<std::mutex> lock(mutex);
  ready = ready || pc->gatheringState() == rtc::PeerConnection::GatheringState::Complete;
  if (!cv.wait_for(lock, std::chrono::seconds(15), [&] { return ready; }))
    throw std::runtime_error("ICE gathering timed out");
  auto description = pc->localDescription();
  if (!description) throw std::runtime_error("local SDP unavailable");
  return static_cast<std::string>(*description);
}
void onBinary(const std::shared_ptr<rtc::DataChannel> &dc,
              std::function<void(std::vector<char>)> f) {
  dc->onMessage([f = std::move(f)](rtc::message_variant msg) {
    if (auto *b = std::get_if<rtc::binary>(&msg)) {
      std::vector<char> v;
      v.reserve(b->size());
      for (auto x : *b)
        v.push_back(static_cast<char>(x));
      f(std::move(v));
    }
  });
}
} // namespace
DataChannelClientTransport::~DataChannelClientTransport() { disconnect(); }
bool DataChannelClientTransport::connect(const std::string &host,
                                         uint16_t port) {
  disconnect();
  if (port == UINT16_MAX) {
    std::lock_guard<std::mutex> l(mutex);
    error = "WebSocket signaling port would overflow";
    return false;
  }
  {
    std::lock_guard<std::mutex> l(mutex);
    connecting = true;
    error.clear();
  }
  try {
    auto p = std::make_shared<rtc::PeerConnection>(rtc::Configuration{});
    auto ws = std::make_shared<rtc::WebSocket>();
    p->onStateChange([this](rtc::PeerConnection::State state) {
      if (state == rtc::PeerConnection::State::Failed || state == rtc::PeerConnection::State::Closed) {
        std::lock_guard<std::mutex> l(mutex);
        connected = false;
        connecting = false;
        if (error.empty()) error = "WebRTC peer connection closed";
      }
    });
    p->onLocalDescription([this](const rtc::Description& description) {
      std::shared_ptr<rtc::WebSocket> socket;
      std::string target;
      {
        std::lock_guard<std::mutex> l(mutex);
        socket = signaling;
        target = peer_id;
      }
      if (socket && socket->isOpen() && !target.empty())
        socket->send(Json{{"type", description.typeString()}, {"to", "host"},
                          {"sdp", static_cast<std::string>(description)}}.dump());
    });
    p->onLocalCandidate([this](const rtc::Candidate& candidate) {
      std::shared_ptr<rtc::WebSocket> socket;
      std::string target;
      {
        std::lock_guard<std::mutex> l(mutex);
        socket = signaling;
        target = peer_id;
      }
      if (socket && socket->isOpen() && !target.empty())
        socket->send(Json{{"type", "candidate"}, {"to", "host"},
                          {"candidate", candidate.candidate()}, {"mid", candidate.mid()}}.dump());
    });
    p->onDataChannel([this](std::shared_ptr<rtc::DataChannel> dc) {
      {
        std::lock_guard<std::mutex> l(mutex);
        if (dc->label() == "blockbit-bulk")
          bulk_channel = dc;
        else
          channel = dc;
      }
      dc->onOpen([this] {
        std::lock_guard<std::mutex> l(mutex);
        if (channel && bulk_channel && channel->isOpen() &&
            bulk_channel->isOpen()) {
          connected = true;
          connecting = false;
        }
      });
      dc->onClosed([this] {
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
      });
    });
    {
      std::lock_guard<std::mutex> l(mutex);
      peer = p;
      signaling = ws;
    }
    ws->onOpen([this, ws] {
      if (!ws->send(Json{{"type", "join"}, {"role", "client"}, {"protocol", 1}}.dump())) {
        std::lock_guard<std::mutex> l(mutex);
        connecting = false;
        error = "Could not send signaling join";
      }
    });
    ws->onMessage([this, p](rtc::message_variant value) {
      const auto* text = std::get_if<std::string>(&value);
      if (!text) return;
      try {
        const Json message = Json::parse(*text);
        const std::string type = message.at("type").get<std::string>();
        if (type == "joined") {
          std::lock_guard<std::mutex> l(mutex);
          peer_id = message.at("peerId").get<std::string>();
        } else if (type == "offer" || type == "answer") {
          p->setRemoteDescription(rtc::Description(message.at("sdp").get<std::string>(), type));
#ifndef __EMSCRIPTEN__
          if (type == "offer") p->setLocalDescription(rtc::Description::Type::Answer);
#endif
        } else if (type == "candidate") {
          p->addRemoteCandidate(rtc::Candidate(message.at("candidate").get<std::string>(),
                                               message.value("mid", std::string{})));
        } else if (type == "error") {
          std::lock_guard<std::mutex> l(mutex);
          error = message.value("message", std::string("Signaling server error"));
          connecting = false;
        }
      } catch (const std::exception& e) {
        std::lock_guard<std::mutex> l(mutex);
        error = std::string("Invalid signaling message: ") + e.what();
        connecting = false;
      }
    });
    ws->onError([this](std::string message) {
      std::lock_guard<std::mutex> l(mutex);
      error = "Signaling WebSocket error: " + message;
      connecting = false;
      connected = false;
    });
    ws->onClosed([this] {
      std::lock_guard<std::mutex> l(mutex);
      if ((connecting || connected) && error.empty()) error = "Signaling WebSocket closed";
      connecting = false;
      connected = false;
    });
    const uint16_t signaling_port = static_cast<uint16_t>(port + 1);
    ws->open("ws://" + host + ":" + std::to_string(signaling_port) + "/client");
    return true;
  } catch (const std::exception &e) {
    std::lock_guard<std::mutex> l(mutex);
    connecting = false;
    error = e.what();
    return false;
  }
}
void DataChannelClientTransport::disconnect() {
  std::shared_ptr<rtc::PeerConnection> p;
  std::shared_ptr<rtc::DataChannel> realtime, bulk;
  std::shared_ptr<rtc::WebSocket> ws;
  {
    std::lock_guard<std::mutex> l(mutex);
    connected = false;
    connecting = false;
    p = std::move(peer);
    realtime = std::move(channel);
    bulk = std::move(bulk_channel);
    ws = std::move(signaling);
    peer_id.clear();
    inbox.clear();
  }
  if (realtime) realtime->close();
  if (bulk) bulk->close();
  if (p) p->close();
  if (ws) ws->close();
}
void DataChannelClientTransport::send(std::vector<char> b) {
  send(std::move(b), TransportLane::Realtime);
}
void DataChannelClientTransport::send(std::vector<char> b, TransportLane lane) {
  std::shared_ptr<rtc::DataChannel> c;
  {
    std::lock_guard<std::mutex> l(mutex);
    c = lane == TransportLane::Bulk ? bulk_channel : channel;
  }
  if (c && c->isOpen() && !b.empty())
    c->send(reinterpret_cast<const rtc::byte *>(b.data()), b.size());
}
std::vector<ReceivedPacket> DataChannelClientTransport::poll() {
  std::lock_guard<std::mutex> l(mutex);
  std::vector<ReceivedPacket> o;
  while (!inbox.empty()) {
    o.push_back(std::move(inbox.front()));
    inbox.pop_front();
  }
  return o;
}
bool DataChannelClientTransport::isConnected() const {
  std::lock_guard<std::mutex> l(mutex);
  return connected;
}
bool DataChannelClientTransport::isConnecting() const {
  std::lock_guard<std::mutex> l(mutex);
  return connecting;
}
void DataChannelServerTransport::start() {
  if (running)
    return;
#ifdef _WIN32
  WSADATA w{};
  const int wsa_result = WSAStartup(MAKEWORD(2, 2), &w);
  if (wsa_result != 0) {
    std::cerr << "[WebRTC] Winsock initialization failed: " << wsa_result
              << '\n';
    return;
  }
#endif
  listener = socket(AF_INET, SOCK_STREAM, 0);
  if (listener == BAD_SOCKET) {
    std::cerr << "[WebRTC] signaling socket creation failed\n";
#ifdef _WIN32
    WSACleanup();
#endif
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
      listen(listener, 32) < 0) {
    closeSocket(listener);
    listener = BAD_SOCKET;
    std::cerr << "[WebRTC] could not listen for TCP signaling on port "
              << port << " (port may already be in use)\n";
#ifdef _WIN32
    WSACleanup();
#endif
    return;
  }
  running = true;
  std::cout << "[WebRTC] TCP signaling listening on port " << port << '\n';
  accept_thread = std::thread(&DataChannelServerTransport::acceptLoop, this);
  if (port == UINT16_MAX) {
    std::cerr << "[WebRTC] WebSocket signaling requires an available port+1\n";
    return;
  }
  try {
    rtc::WebSocketServer::Configuration ws_config;
    ws_config.port = static_cast<uint16_t>(port + 1);
    websocket_server = std::make_unique<rtc::WebSocketServer>(ws_config);
    websocket_server->onClient([this](std::shared_ptr<rtc::WebSocket> ws) {
      onSignalSocket(std::move(ws));
    });
    host_signaling = std::make_shared<rtc::WebSocket>();
    host_signaling->onOpen([this] {
      std::shared_ptr<rtc::WebSocket> ws;
      {
        std::lock_guard<std::mutex> l(mutex);
        ws = host_signaling;
      }
      if (ws) ws->send(Json{{"type", "join"}, {"role", "host"}, {"protocol", 1}}.dump());
    });
    host_signaling->onMessage([this](rtc::message_variant message) {
      if (const auto* text = std::get_if<std::string>(&message))
        onSignalMessage(host_signaling, *text);
    });
    host_signaling->onError([](std::string error) {
      std::cerr << "[WebRTC] host signaling WebSocket error: " << error << '\n';
    });
    host_signaling->open("ws://127.0.0.1:" + std::to_string(port + 1) + "/host");
    std::cout << "[WebRTC] WebSocket signaling listening on port " << port + 1 << '\n';
  } catch (const std::exception& e) {
    std::cerr << "[WebRTC] could not start WebSocket signaling: " << e.what() << '\n';
  }
}
void DataChannelServerTransport::stop() {
  if (!running.exchange(false))
    return;
#ifndef _WIN32
  shutdown(listener, SHUT_RDWR);
#endif
  closeSocket(listener);
  listener = BAD_SOCKET;
  if (accept_thread.joinable())
    accept_thread.join();
  if (host_signaling) host_signaling->close();
  host_signaling.reset();
  if (websocket_server) websocket_server->stop();
  websocket_server.reset();
  std::unordered_map<uint32_t, Peer> closing;
  {
    std::lock_guard<std::mutex> l(mutex);
    closing.swap(peers);
    signal_sockets.clear();
    signal_to_game_id.clear();
    game_to_signal_id.clear();
    host_ready = false;
    inbox.clear();
  }
  for (auto &[id, p] : closing) {
    (void)id;
    if (p.realtime)
      p.realtime->close();
    if (p.bulk)
      p.bulk->close();
    if (p.pc)
      p.pc->close();
  }
#ifdef _WIN32
  WSACleanup();
#endif
}
void DataChannelServerTransport::acceptLoop() {
  while (running) {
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
    if (s == BAD_SOCKET) {
      if (!running)
        break;
      continue;
    }
    setSocketTimeout(s);
    signalClient(static_cast<std::intptr_t>(s));
  }
}
void DataChannelServerTransport::signalClient(std::intptr_t raw) {
  Socket s = static_cast<Socket>(raw);
  uint32_t id = next_id++;
  try {
    rtc::Configuration config;
    config.disableAutoNegotiation = true;
    auto pc = std::make_shared<rtc::PeerConnection>(config);
    rtc::DataChannelInit realtime_init;
    realtime_init.reliability.unordered = true;
    realtime_init.reliability.maxRetransmits = 0;
    auto realtime = pc->createDataChannel("blockbit-realtime", realtime_init);
    rtc::DataChannelInit bulk_init;
    auto bulk = pc->createDataChannel("blockbit-bulk", bulk_init);
    {
      std::lock_guard<std::mutex> l(mutex);
      peers[id] = {pc, realtime, bulk};
    }
    pc->onStateChange([this, id](rtc::PeerConnection::State st) {
      if (st == rtc::PeerConnection::State::Failed ||
          st == rtc::PeerConnection::State::Closed) {
        std::lock_guard<std::mutex> l(mutex);
        peers.erase(id);
      }
    });
    auto on_packet = [this, id](std::vector<char> b) {
      if (b.empty())
        return;
      auto t = static_cast<PacketType>(static_cast<uint8_t>(b[0]));
      b.erase(b.begin());
      std::lock_guard<std::mutex> l(mutex);
      if (peers.count(id))
        inbox.push_back({id, t, std::move(b)});
    };
    onBinary(realtime, on_packet);
    onBinary(bulk, on_packet);
    auto offer = waitSdp(pc, rtc::Description::Type::Offer);
    if (!sendLine(s, Json{{"sdp", offer}}.dump()))
      throw std::runtime_error("offer send failed");
    std::string line;
    if (!recvLine(s, line))
      throw std::runtime_error("answer missing");
    Json answer;
    try {
      answer = Json::parse(line);
    } catch (const Json::parse_error &e) {
      throw std::runtime_error(std::string("invalid signaling answer JSON: ") +
                               e.what());
    }
    if (!answer.is_object() || !answer.contains("sdp") ||
        !answer["sdp"].is_string())
      throw std::runtime_error("signaling answer JSON must contain string sdp");
    pc->setRemoteDescription(
        rtc::Description(answer.at("sdp").get<std::string>(), "answer"));
    closeSocket(s);
  } catch (const std::exception &e) {
    closeSocket(s);
    std::cerr << "[WebRTC] signaling failed: " << e.what() << '\n';
    Peer failed;
    {
      std::lock_guard<std::mutex> l(mutex);
      auto it = peers.find(id);
      if (it != peers.end()) {
        failed = std::move(it->second);
        peers.erase(it);
      }
    }
    if (failed.pc)
      failed.pc->close();
  }
}
void DataChannelServerTransport::onSignalSocket(std::shared_ptr<rtc::WebSocket> socket) {
  socket->onMessage([this, socket](rtc::message_variant message) {
    if (const auto* text = std::get_if<std::string>(&message))
      onSignalMessage(socket, *text);
  });
  socket->onClosed([this, socket] {
    std::string peer_id;
    uint32_t game_id = 0;
    bool was_host = false;
    {
      std::lock_guard<std::mutex> l(mutex);
      was_host = socket == host_signaling || socket->path().value_or("") == "/host";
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
      std::vector<uint32_t> ids;
      {
        std::lock_guard<std::mutex> l(mutex);
        ids.reserve(signal_to_game_id.size());
        for (const auto& entry : signal_to_game_id) ids.push_back(entry.second);
      }
      for (uint32_t id : ids) closeHostPeer(id);
    } else if (!peer_id.empty()) {
      closeHostPeer(game_id);
      sendSignal("host", Json{{"type", "leave"}, {"peerId", peer_id}}.dump());
    }
  });
}

void DataChannelServerTransport::onSignalMessage(
    const std::shared_ptr<rtc::WebSocket>& socket, const std::string& text) {
  try {
    Json message = Json::parse(text);
    const std::string type = message.at("type").get<std::string>();
    const std::string path = socket->path().value_or("");
    const bool is_host = socket == host_signaling || path == "/host";
    if (is_host && type == "peer_joined") {
      const std::string peer_id = message.at("peerId").get<std::string>();
      uint32_t id = 0;
      {
        std::lock_guard<std::mutex> l(mutex);
        auto it = signal_to_game_id.find(peer_id);
        if (it != signal_to_game_id.end()) id = it->second;
      }
      if (id) createHostPeer(id);
      return;
    }
    if (is_host && type == "leave") {
      const std::string peer_id = message.at("peerId").get<std::string>();
      uint32_t id = 0;
      {
        std::lock_guard<std::mutex> l(mutex);
        auto it = signal_to_game_id.find(peer_id);
        if (it != signal_to_game_id.end()) id = it->second;
      }
      if (id) closeHostPeer(id);
      return;
    }
    if (type == "join") {
      if (message.value("protocol", 0) != 1) {
        socket->send(Json{{"type", "error"}, {"message", "Unsupported signaling protocol"}}.dump());
        socket->close();
        return;
      }
      const std::string role = message.value("role", std::string{});
      if (is_host && role == "host") {
        {
          std::lock_guard<std::mutex> l(mutex);
          signal_sockets["host"] = socket;
          host_ready = true;
        }
        socket->send(Json{{"type", "joined"}, {"peerId", "host"}}.dump());
        return;
      }
      if (!is_host && role == "client") {
        uint32_t id = 0;
        std::string peer_id;
        bool ready = false;
        {
          std::lock_guard<std::mutex> l(mutex);
          ready = host_ready;
          if (ready) {
            id = next_id++;
            peer_id = "client-" + std::to_string(id);
            signal_sockets[peer_id] = socket;
            signal_to_game_id[peer_id] = id;
            game_to_signal_id[id] = peer_id;
          }
        }
        if (!ready) {
          socket->send(Json{{"type", "error"}, {"message", "Game host is not ready"}}.dump());
          socket->close();
          return;
        }
        socket->send(Json{{"type", "joined"}, {"peerId", peer_id}, {"hostPeerId", "host"}}.dump());
        sendSignal("host", Json{{"type", "peer_joined"}, {"peerId", peer_id}}.dump());
        return;
      }
      socket->send(Json{{"type", "error"}, {"message", "Invalid signaling role"}}.dump());
      socket->close();
      return;
    }

    std::string from;
    std::string to;
    std::shared_ptr<rtc::PeerConnection> pc;
    std::shared_ptr<rtc::WebSocket> destination_socket;
    {
      std::lock_guard<std::mutex> l(mutex);
      if (is_host) {
        from = "host";
      } else {
        for (const auto& [id, ws] : signal_sockets) {
          if (ws == socket) { from = id; break; }
        }
      }
      to = message.value("to", std::string{});
      if (from.empty() || to.empty() || from == to) return;
      message["from"] = from;
      auto destination = signal_sockets.find(to);
      if (destination == signal_sockets.end()) return;
      destination_socket = destination->second;
      if ((type == "answer" || type == "candidate") && to == "host") {
        auto id = signal_to_game_id.find(from);
        if (id != signal_to_game_id.end()) {
          auto peer = peers.find(id->second);
          if (peer != peers.end()) pc = peer->second.pc;
        }
      } else if (type == "offer" || type == "answer" || type == "candidate") {
        // Send after releasing the signaling map lock so a close callback
        // cannot re-enter this handler while it is held.
      }
    }
    if (destination_socket && !(to == "host" && pc) &&
        (type == "offer" || type == "answer" || type == "candidate"))
      destination_socket->send(message.dump());
    if (!pc) return;
    if (type == "answer")
      pc->setRemoteDescription(rtc::Description(message.at("sdp").get<std::string>(), "answer"));
    else if (type == "candidate")
      pc->addRemoteCandidate(rtc::Candidate(message.at("candidate").get<std::string>(),
                                           message.value("mid", std::string{})));
  } catch (const std::exception& e) {
    std::cerr << "[WebRTC] invalid signaling message: " << e.what() << '\n';
  }
}

void DataChannelServerTransport::sendSignal(const std::string& to, const std::string& text) {
  std::shared_ptr<rtc::WebSocket> destination;
  try {
    Json message = Json::parse(text);
    {
      std::lock_guard<std::mutex> l(mutex);
      auto it = signal_sockets.find(to);
      if (it == signal_sockets.end()) return;
      destination = it->second;
    }
    if (!destination->isOpen()) return;
    Json routed = message;
    routed["to"] = to;
    routed["from"] = "host";
    destination->send(routed.dump());
  } catch (const std::exception& e) {
    std::cerr << "[WebRTC] signaling send failed: " << e.what() << '\n';
  }
}

void DataChannelServerTransport::createHostPeer(uint32_t id) {
  std::string peer_id;
  {
    std::lock_guard<std::mutex> l(mutex);
    auto it = game_to_signal_id.find(id);
    if (it == game_to_signal_id.end() || peers.count(id)) return;
    peer_id = it->second;
  }
  try {
    rtc::Configuration config;
#ifndef __EMSCRIPTEN__
    config.disableAutoNegotiation = true;
#endif
    auto pc = std::make_shared<rtc::PeerConnection>(config);
    pc->onLocalDescription([this, peer_id](const rtc::Description& description) {
      Json message{{"type", description.typeString()}, {"to", peer_id},
                   {"sdp", static_cast<std::string>(description)}};
      sendSignal(peer_id, message.dump());
    });
    pc->onLocalCandidate([this, peer_id](const rtc::Candidate& candidate) {
      Json message{{"type", "candidate"}, {"to", peer_id},
                   {"candidate", candidate.candidate()}, {"mid", candidate.mid()}};
      sendSignal(peer_id, message.dump());
    });
    pc->onStateChange([this, id](rtc::PeerConnection::State state) {
      if (state == rtc::PeerConnection::State::Failed || state == rtc::PeerConnection::State::Closed)
        closeHostPeer(id);
    });
    rtc::DataChannelInit realtime_init;
    realtime_init.reliability.unordered = true;
    realtime_init.reliability.maxRetransmits = 0;
    auto realtime = pc->createDataChannel("blockbit-realtime", realtime_init);
    auto bulk = pc->createDataChannel("blockbit-bulk");
    auto on_packet = [this, id](std::vector<char> bytes) {
      if (bytes.empty()) return;
      const auto type = static_cast<PacketType>(static_cast<uint8_t>(bytes.front()));
      bytes.erase(bytes.begin());
      std::lock_guard<std::mutex> l(mutex);
      if (peers.count(id)) inbox.push_back({id, type, std::move(bytes)});
    };
    onBinary(realtime, on_packet);
    onBinary(bulk, on_packet);
    {
      std::lock_guard<std::mutex> l(mutex);
      peers[id] = {pc, realtime, bulk};
    }
#ifndef __EMSCRIPTEN__
    pc->setLocalDescription(rtc::Description::Type::Offer);
#endif
  } catch (const std::exception& e) {
    std::cerr << "[WebRTC] peer setup failed: " << e.what() << '\n';
    closeHostPeer(id);
  }
}

void DataChannelServerTransport::closeHostPeer(uint32_t id) {
  Peer peer;
  {
    std::lock_guard<std::mutex> l(mutex);
    auto it = peers.find(id);
    if (it == peers.end()) return;
    peer = std::move(it->second);
    peers.erase(it);
  }
  if (peer.realtime) peer.realtime->close();
  if (peer.bulk) peer.bulk->close();
  if (peer.pc) peer.pc->close();
}
void DataChannelServerTransport::send(uint32_t id, std::vector<char> b) {
  send(id, std::move(b), TransportLane::Realtime);
}
void DataChannelServerTransport::send(uint32_t id, std::vector<char> b,
                                      TransportLane lane) {
  std::shared_ptr<rtc::DataChannel> c;
  {
    std::lock_guard<std::mutex> l(mutex);
    auto i = peers.find(id);
    if (i != peers.end())
      c = lane == TransportLane::Bulk ? i->second.bulk : i->second.realtime;
  }
  if (c && c->isOpen() && !b.empty())
    c->send(reinterpret_cast<const rtc::byte *>(b.data()), b.size());
}
void DataChannelServerTransport::broadcast(const std::vector<char> &b) {
  broadcast(b, TransportLane::Realtime);
}
void DataChannelServerTransport::broadcast(const std::vector<char> &b,
                                           TransportLane lane) {
  std::vector<uint32_t> ids = clientIds();
  for (auto id : ids)
    send(id, b, lane);
}
void DataChannelServerTransport::broadcastExcept(uint32_t except,
                                                 const std::vector<char> &b) {
  auto ids = clientIds();
  for (auto id : ids)
    if (id != except)
      send(id, b);
}
void DataChannelServerTransport::disconnect(uint32_t id) {
  Peer p;
  {
    std::lock_guard<std::mutex> l(mutex);
    auto i = peers.find(id);
    if (i == peers.end())
      return;
    p = std::move(i->second);
    peers.erase(i);
  }
  if (p.realtime)
    p.realtime->close();
  if (p.bulk)
    p.bulk->close();
  if (p.pc)
    p.pc->close();
}
std::vector<uint32_t> DataChannelServerTransport::clientIds() {
  std::lock_guard<std::mutex> l(mutex);
  std::vector<uint32_t> o;
  for (auto &[id, p] : peers)
    if (p.realtime && p.realtime->isOpen())
      o.push_back(id);
  return o;
}
std::vector<IncomingPacket> DataChannelServerTransport::poll() {
  std::lock_guard<std::mutex> l(mutex);
  std::vector<IncomingPacket> o;
  while (!inbox.empty()) {
    o.push_back(std::move(inbox.front()));
    inbox.pop_front();
  }
  return o;
}
