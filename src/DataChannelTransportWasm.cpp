#include "../include/DataChannelTransport.hpp"
#include "../include/NetworkConfig.hpp"

#include <emscripten/emscripten.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <iostream>

using Json = nlohmann::json;

namespace {
bool exceedsBufferedLimit(const std::shared_ptr<rtc::DataChannel>& dc,
                          std::size_t incoming, std::size_t limit) {
  if (!dc) return true;
  const std::size_t buffered = dc->bufferedAmount();
  if (buffered >= limit) return true;
  return incoming > limit - buffered;
}

void receiveBinary(const std::shared_ptr<rtc::DataChannel>& channel,
                   const std::function<void(std::vector<char>)>& callback) {
  channel->onMessage([callback](rtc::message_variant message) {
    if (const auto* bytes = std::get_if<rtc::binary>(&message)) {
      if (bytes->size() > BLOCKBIT_MAX_NETWORK_PACKET_BYTES) {
        std::cerr << "[WebRTC][wasm] dropping oversized inbound packet ("
                  << bytes->size() << " bytes)\n";
        return;
      }
      std::vector<char> packet;
      packet.reserve(bytes->size());
      for (rtc::byte byte : *bytes) packet.push_back(static_cast<char>(byte));
      callback(std::move(packet));
    }
  });
}

const char* peerStateName(rtc::PeerConnection::State state) {
  switch (state) {
    case rtc::PeerConnection::State::New: return "new";
    case rtc::PeerConnection::State::Connecting: return "connecting";
    case rtc::PeerConnection::State::Connected: return "connected";
    case rtc::PeerConnection::State::Disconnected: return "disconnected";
    case rtc::PeerConnection::State::Failed: return "failed";
    case rtc::PeerConnection::State::Closed: return "closed";
  }
  return "unknown";
}

void resetChannelCallbacks(const std::shared_ptr<rtc::DataChannel>& dc) {
  if (!dc) return;
  dc->onOpen(nullptr);
  dc->onClosed(nullptr);
  dc->onError(nullptr);
  dc->onMessage(nullptr);
}

void resetPeerCallbacks(const std::shared_ptr<rtc::PeerConnection>& pc) {
  if (!pc) return;
  pc->onStateChange(nullptr);
  pc->onGatheringStateChange(nullptr);
  pc->onLocalDescription(nullptr);
  pc->onLocalCandidate(nullptr);
  pc->onDataChannel(nullptr);
}

void resetWebSocketCallbacks(const std::shared_ptr<rtc::WebSocket>& ws) {
  if (!ws) return;
  ws->onOpen(nullptr);
  ws->onMessage(nullptr);
  ws->onError(nullptr);
  ws->onClosed(nullptr);
}

bool pageIsSecure() {
  return EM_ASM_INT({
    return (typeof window !== 'undefined' && window.location &&
            window.location.protocol === 'https:') ? 1 : 0;
  }) != 0;
}

// Reject malformed addresses before handing them to WebSocket. The
// datachannel-wasm JS shim calls `new WebSocket(url)` without a try/catch, so
// a syntax error there escapes back into the WASM runtime and aborts the app
// instead of surfacing through the normal connection error path.
bool isValidSignalingUrl(const std::string& url) {
  return EM_ASM_INT({
    try {
      const parsed = new URL(UTF8ToString($0));
      return (parsed.protocol === 'ws:' || parsed.protocol === 'wss:') &&
                     parsed.hostname.length > 0
               ? 1
               : 0;
    } catch (e) {
      return 0;
    }
  }, url.c_str()) != 0;
}
}  // namespace

DataChannelClientTransport::~DataChannelClientTransport() { disconnect(); }

bool DataChannelClientTransport::connect(const std::string& host, uint16_t port) {
  disconnect();
  if (port == UINT16_MAX) {
    std::lock_guard<std::mutex> lock(mutex);
    error = "WebSocket signaling port would overflow";
    return false;
  }
  const uint16_t signaling_port = static_cast<uint16_t>(port + 1);
  const std::string url = buildSignalingUrl(host, signaling_port, pageIsSecure());
  if (!isValidSignalingUrl(url)) {
    std::lock_guard<std::mutex> lock(mutex);
    error = "Invalid server address";
    return false;
  }
  {
    std::lock_guard<std::mutex> lock(mutex);
    connecting = true;
    error.clear();
  }
  try {
    auto pc = std::make_shared<rtc::PeerConnection>(makeRtcConfigurationFromSettings());
    auto ws = std::make_shared<rtc::WebSocket>();
    pc->onStateChange([this](rtc::PeerConnection::State state) {
      std::cerr << "[WebRTC][wasm][client] peer state: " << peerStateName(state)
                << '\n';
      if (state == rtc::PeerConnection::State::Failed ||
          state == rtc::PeerConnection::State::Closed) {
        std::lock_guard<std::mutex> lock(mutex);
        connected = false;
        connecting = false;
        if (error.empty()) error = "WebRTC peer connection closed";
      }
    });
    pc->onLocalDescription([this](const rtc::Description& description) {
      std::shared_ptr<rtc::WebSocket> socket;
      std::string id;
      {
        std::lock_guard<std::mutex> lock(mutex);
        socket = signaling;
        id = peer_id;
      }
      if (socket && socket->isOpen() && !id.empty()) {
        if (!socket->send(Json{{"type", description.typeString()}, {"to", "host"},
                               {"sdp", static_cast<std::string>(description)}}.dump())) {
          std::cerr << "[WebRTC][wasm][client] failed to send local description\n";
        }
      }
    });
    pc->onLocalCandidate([this](const rtc::Candidate& candidate) {
      std::shared_ptr<rtc::WebSocket> socket;
      std::string id;
      {
        std::lock_guard<std::mutex> lock(mutex);
        socket = signaling;
        id = peer_id;
      }
      if (socket && socket->isOpen() && !id.empty()) {
        if (!socket->send(Json{{"type", "candidate"}, {"to", "host"},
                               {"candidate", candidate.candidate()}, {"mid", candidate.mid()}}.dump())) {
          std::cerr << "[WebRTC][wasm][client] failed to send local candidate\n";
        }
      }
    });
    pc->onDataChannel([this](std::shared_ptr<rtc::DataChannel> dc) {
      {
        std::lock_guard<std::mutex> lock(mutex);
        if (dc->label() == "blockbit-bulk") bulk_channel = dc;
        else if (dc->label() == "blockbit-control") control_channel = dc;
        else channel = dc;
      }
      dc->onOpen([this] {
        std::lock_guard<std::mutex> lock(mutex);
        if (channel && control_channel && bulk_channel &&
            channel->isOpen() && control_channel->isOpen() && bulk_channel->isOpen()) {
          connected = true;
          connecting = false;
        }
      });
      dc->onClosed([this] {
        std::cerr << "[WebRTC][wasm][client] data channel closed\n";
        std::lock_guard<std::mutex> lock(mutex);
        connected = false;
        connecting = false;
        if (error.empty()) error = "WebRTC data channel closed";
      });
      dc->onError([this](std::string message) {
        std::cerr << "[WebRTC][wasm][client] data channel error: " << message
                  << '\n';
        std::lock_guard<std::mutex> lock(mutex);
        connected = false;
        connecting = false;
        error = "WebRTC data channel error: " + message;
      });
      receiveBinary(dc, [this](std::vector<char> bytes) {
        if (bytes.empty()) return;
        const auto type = static_cast<PacketType>(static_cast<uint8_t>(bytes.front()));
        bytes.erase(bytes.begin());
        std::lock_guard<std::mutex> lock(mutex);
        inbox.push_back({type, std::move(bytes)});
      });
    });
    {
      std::lock_guard<std::mutex> lock(mutex);
      peer = pc;
      signaling = ws;
      peer_id.clear();
      connected = false;
    }
    ws->onOpen([ws] {
      if (!ws->send(Json{{"type", "join"}, {"role", "client"}, {"protocol", 1}}.dump())) {
        std::cerr << "[WebRTC][wasm][client] could not send signaling join\n";
        ws->close();
      }
    });
    ws->onMessage([this, pc](rtc::message_variant message) {
      const auto* text = std::get_if<std::string>(&message);
      if (!text) return;
      try {
        const Json data = Json::parse(*text);
        const std::string type = data.at("type").get<std::string>();
        if (type == "joined") {
          std::lock_guard<std::mutex> lock(mutex);
          peer_id = data.at("peerId").get<std::string>();
        } else if (type == "offer" || type == "answer") {
          pc->setRemoteDescription(rtc::Description(data.at("sdp").get<std::string>(), type));
        } else if (type == "candidate") {
          pc->addRemoteCandidate(rtc::Candidate(data.at("candidate").get<std::string>(),
                                                data.value("mid", std::string{})));
        } else if (type == "error") {
          std::lock_guard<std::mutex> lock(mutex);
          error = data.value("message", std::string("Signaling server error"));
          connecting = false;
        }
      } catch (const std::exception& e) {
        std::lock_guard<std::mutex> lock(mutex);
        error = std::string("Invalid signaling message: ") + e.what();
        connecting = false;
      }
    });
    ws->onError([this](std::string message) {
      std::cerr << "[WebRTC][wasm][client] signaling error: " << message << '\n';
      std::lock_guard<std::mutex> lock(mutex);
      error = "Signaling WebSocket error: " + message;
      connecting = false;
      connected = false;
    });
    ws->onClosed([this] {
      std::lock_guard<std::mutex> lock(mutex);
      if ((connecting || connected) && error.empty()) error = "Signaling WebSocket closed";
      connecting = false;
      connected = false;
    });

    std::cout << "[WebRTC][wasm][client] connecting signaling to " << url << '\n';
    ws->open(url);
    return true;
  } catch (const std::exception& e) {
    std::lock_guard<std::mutex> lock(mutex);
    connecting = false;
    error = e.what();
    return false;
  }
}

void DataChannelClientTransport::disconnect() {
  std::shared_ptr<rtc::PeerConnection> pc;
  std::shared_ptr<rtc::DataChannel> realtime, control, bulk;
  std::shared_ptr<rtc::WebSocket> ws;
  {
    std::lock_guard<std::mutex> lock(mutex);
    connected = false;
    connecting = false;
    pc = std::move(peer);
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
  resetPeerCallbacks(pc);
  resetWebSocketCallbacks(ws);
  if (realtime) realtime->close();
  if (control) control->close();
  if (bulk) bulk->close();
  if (pc) pc->close();
  if (ws) ws->close();
}

bool DataChannelClientTransport::send(std::vector<char> bytes) {
  return send(std::move(bytes), TransportLane::Realtime);
}

bool DataChannelClientTransport::send(std::vector<char> bytes, TransportLane lane) {
  if (bytes.empty()) return true;
  if (bytes.size() > BLOCKBIT_MAX_NETWORK_PACKET_BYTES) {
    std::cerr << "[WebRTC][wasm][client] refusing oversized packet ("
              << bytes.size() << " bytes)\n";
    return false;
  }
  std::shared_ptr<rtc::DataChannel> dc;
  {
    std::lock_guard<std::mutex> lock(mutex);
    if (lane == TransportLane::Bulk)
      dc = bulk_channel;
    else if (lane == TransportLane::Control)
      dc = control_channel;
    else
      dc = channel;
  }
  if (!dc || !dc->isOpen()) return false;

  const std::size_t buffered_limit =
      lane == TransportLane::Bulk ? BLOCKBIT_BULK_BUFFER_LIMIT_BYTES :
      lane == TransportLane::Control ? BLOCKBIT_CONTROL_BUFFER_LIMIT_BYTES :
                                      BLOCKBIT_REALTIME_BUFFER_LIMIT_BYTES;
  if (exceedsBufferedLimit(dc, bytes.size(), buffered_limit)) return false;

  try {
    return dc->send(reinterpret_cast<const rtc::byte*>(bytes.data()), bytes.size());
  } catch (const std::exception& e) {
    std::cerr << "[WebRTC][wasm][client] send failed: " << e.what() << '\n';
    return false;
  }
}

std::vector<ReceivedPacket> DataChannelClientTransport::poll() {
  std::lock_guard<std::mutex> lock(mutex);
  std::vector<ReceivedPacket> result;
  while (!inbox.empty()) {
    result.push_back(std::move(inbox.front()));
    inbox.pop_front();
  }
  return result;
}

bool DataChannelClientTransport::isConnected() const {
  std::lock_guard<std::mutex> lock(mutex);
  return connected;
}

bool DataChannelClientTransport::isConnecting() const {
  std::lock_guard<std::mutex> lock(mutex);
  return connecting;
}

// Hosting a listen server from a browser tab is not supported: the server
// transport is a stub and the UI hides the Host action on Emscripten. Keep the
// symbols so the shared client/server code still links, but fail loudly if
// someone constructs it.
void DataChannelServerTransport::start() {
  running = false;
  std::cerr << "[WebRTC][wasm] hosting is not supported in browser builds (port "
            << port << ")\n";
}
void DataChannelServerTransport::stop() { running = false; }
std::vector<IncomingPacket> DataChannelServerTransport::poll() { return {}; }
bool DataChannelServerTransport::send(uint32_t, std::vector<char>) { return false; }
bool DataChannelServerTransport::send(uint32_t, std::vector<char>, TransportLane) { return false; }
bool DataChannelServerTransport::broadcast(const std::vector<char>&) { return false; }
bool DataChannelServerTransport::broadcast(const std::vector<char>&, TransportLane) { return false; }
bool DataChannelServerTransport::broadcastExcept(uint32_t, const std::vector<char>&) { return false; }
bool DataChannelServerTransport::broadcastExcept(uint32_t, const std::vector<char>&, TransportLane) { return false; }
void DataChannelServerTransport::disconnect(uint32_t) {}
std::vector<uint32_t> DataChannelServerTransport::clientIds() { return {}; }
