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
Socket connectTcp(const std::string &host, uint16_t port) {
  addrinfo hints{};
  hints.ai_socktype = SOCK_STREAM;
  hints.ai_family = AF_UNSPEC;
  addrinfo *list = nullptr;
  auto ps = std::to_string(port);
  if (getaddrinfo(host.c_str(), ps.c_str(), &hints, &list))
    return BAD_SOCKET;
  Socket s = BAD_SOCKET;
  for (auto *a = list; a; a = a->ai_next) {
    s = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
    if (s == BAD_SOCKET)
      continue;
    if (connect(s, a->ai_addr, static_cast<int>(a->ai_addrlen)) == 0)
      break;
    closeSocket(s);
    s = BAD_SOCKET;
  }
  freeaddrinfo(list);
  if (s != BAD_SOCKET)
    setSocketTimeout(s);
  return s;
}
std::string waitSdp(const std::shared_ptr<rtc::PeerConnection> &pc,
                    rtc::Description::Type type) {
  std::mutex m;
  std::condition_variable cv;
  bool ready = false;
  pc->onGatheringStateChange([&](rtc::PeerConnection::GatheringState st) {
    if (st == rtc::PeerConnection::GatheringState::Complete) {
      std::lock_guard<std::mutex> l(m);
      ready = true;
      cv.notify_all();
    }
  });
  pc->setLocalDescription(type);
  std::unique_lock<std::mutex> l(m);
  ready = ready ||
          pc->gatheringState() == rtc::PeerConnection::GatheringState::Complete;
  if (!cv.wait_for(l, std::chrono::seconds(15), [&] { return ready; }))
    throw std::runtime_error("ICE gathering timed out");
  auto d = pc->localDescription();
  if (!d)
    throw std::runtime_error("local SDP unavailable");
  return static_cast<std::string>(*d);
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
  {
    std::lock_guard<std::mutex> l(mutex);
    connecting = true;
    error.clear();
  }
  Socket s = connectTcp(host, port);
  if (s == BAD_SOCKET) {
    std::lock_guard<std::mutex> l(mutex);
    connecting = false;
    error = "TCP signaling connection failed";
    return false;
  }
  try {
    rtc::Configuration config;
    config.disableAutoNegotiation = true;
    auto p = std::make_shared<rtc::PeerConnection>(config);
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
      onBinary(dc, [this](std::vector<char> b) {
        if (b.empty())
          return;
        auto t = static_cast<PacketType>(static_cast<uint8_t>(b[0]));
        b.erase(b.begin());
        std::lock_guard<std::mutex> l(mutex);
        inbox.push_back({t, std::move(b)});
      });
    });
    std::string line;
    if (!recvLine(s, line))
      throw std::runtime_error("signaling offer missing");
    Json offer;
    try {
      offer = Json::parse(line);
    } catch (const Json::parse_error &e) {
      throw std::runtime_error(std::string("invalid signaling offer JSON: ") +
                               e.what());
    }
    if (!offer.is_object() || !offer.contains("sdp") ||
        !offer["sdp"].is_string())
      throw std::runtime_error("signaling offer JSON must contain string sdp");
    rtc::Description remote(offer.at("sdp").get<std::string>(),
                            rtc::Description::Type::Offer);
    p->setRemoteDescription(std::move(remote));
    auto answer = waitSdp(p, rtc::Description::Type::Answer);
    if (!sendLine(s, Json{{"sdp", answer}}.dump()))
      throw std::runtime_error("signaling answer failed");
    closeSocket(s);
    {
      std::lock_guard<std::mutex> l(mutex);
      peer = std::move(p);
    }
    return true;
  } catch (const std::exception &e) {
    closeSocket(s);
    std::lock_guard<std::mutex> l(mutex);
    connecting = false;
    error = e.what();
    return false;
  }
}
void DataChannelClientTransport::disconnect() {
  std::lock_guard<std::mutex> l(mutex);
  connected = false;
  connecting = false;
  if (channel)
    channel->close();
  if (bulk_channel)
    bulk_channel->close();
  if (peer)
    peer->close();
  channel.reset();
  bulk_channel.reset();
  peer.reset();
  inbox.clear();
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
  std::unordered_map<uint32_t, Peer> closing;
  {
    std::lock_guard<std::mutex> l(mutex);
    closing.swap(peers);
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
