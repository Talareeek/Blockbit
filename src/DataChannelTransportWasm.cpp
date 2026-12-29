#include "../include/DataChannelTransport.hpp"

#include <nlohmann/json.hpp>

using Json = nlohmann::json;

namespace {
void receiveBinary(const std::shared_ptr<rtc::DataChannel>& channel,
                   const std::function<void(std::vector<char>)>& callback) {
  channel->onMessage([callback](rtc::message_variant message) {
    if (const auto* bytes = std::get_if<rtc::binary>(&message)) {
      std::vector<char> packet;
      packet.reserve(bytes->size());
      for (rtc::byte byte : *bytes) packet.push_back(static_cast<char>(byte));
      callback(std::move(packet));
    }
  });
}
}

DataChannelClientTransport::~DataChannelClientTransport() { disconnect(); }

bool DataChannelClientTransport::connect(const std::string& host, uint16_t port) {
  disconnect();
  if (port == UINT16_MAX) {
    std::lock_guard<std::mutex> lock(mutex);
    error = "WebSocket signaling port would overflow";
    return false;
  }
  {
    std::lock_guard<std::mutex> lock(mutex);
    connecting = true;
    error.clear();
  }
  try {
    auto pc = std::make_shared<rtc::PeerConnection>(rtc::Configuration{});
    auto ws = std::make_shared<rtc::WebSocket>();
    pc->onStateChange([this](rtc::PeerConnection::State state) {
      if (state == rtc::PeerConnection::State::Failed || state == rtc::PeerConnection::State::Closed) {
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
      if (socket && socket->isOpen() && !id.empty())
        socket->send(Json{{"type", description.typeString()}, {"to", "host"},
                          {"sdp", static_cast<std::string>(description)}}.dump());
    });
    pc->onLocalCandidate([this](const rtc::Candidate& candidate) {
      std::shared_ptr<rtc::WebSocket> socket;
      std::string id;
      {
        std::lock_guard<std::mutex> lock(mutex);
        socket = signaling;
        id = peer_id;
      }
      if (socket && socket->isOpen() && !id.empty())
        socket->send(Json{{"type", "candidate"}, {"to", "host"},
                          {"candidate", candidate.candidate()}, {"mid", candidate.mid()}}.dump());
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
        std::lock_guard<std::mutex> lock(mutex);
        connected = false;
        connecting = false;
        if (error.empty()) error = "WebRTC data channel closed";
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
    }
    ws->onOpen([ws] {
      if (!ws->send(Json{{"type", "join"}, {"role", "client"}, {"protocol", 1}}.dump()))
        ws->close();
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

    const uint16_t signaling_port = static_cast<uint16_t>(port + 1);
    std::string authority = host;
    if (authority.starts_with("ws://")) authority.erase(0, 5);
    if (authority.starts_with("wss://")) authority.erase(0, 6);
    ws->open("ws://" + authority + ":" + std::to_string(signaling_port) + "/client");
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
  if (realtime) realtime->close();
  if (control) control->close();
  if (bulk) bulk->close();
  if (pc) pc->close();
  if (ws) ws->close();
}

void DataChannelClientTransport::send(std::vector<char> bytes) {
  send(std::move(bytes), TransportLane::Realtime);
}
void DataChannelClientTransport::send(std::vector<char> bytes, TransportLane lane) {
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
  if (dc && dc->isOpen() && !bytes.empty())
    dc->send(reinterpret_cast<const rtc::byte*>(bytes.data()), bytes.size());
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

void DataChannelServerTransport::start() { running = false; }
void DataChannelServerTransport::stop() { running = false; }
std::vector<IncomingPacket> DataChannelServerTransport::poll() { return {}; }
void DataChannelServerTransport::send(uint32_t, std::vector<char>) {}
void DataChannelServerTransport::send(uint32_t, std::vector<char>, TransportLane) {}
void DataChannelServerTransport::broadcast(const std::vector<char>&) {}
void DataChannelServerTransport::broadcast(const std::vector<char>&, TransportLane) {}
void DataChannelServerTransport::broadcastExcept(uint32_t, const std::vector<char>&) {}
void DataChannelServerTransport::disconnect(uint32_t) {}
std::vector<uint32_t> DataChannelServerTransport::clientIds() { return {}; }
