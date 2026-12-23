#ifndef DATA_CHANNEL_TRANSPORT_HPP
#define DATA_CHANNEL_TRANSPORT_HPP
#include "ClientTransport.hpp"
#include "ServerTransport.hpp"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <rtc/peerconnection.hpp>
#include <thread>
#include <unordered_map>

class DataChannelClientTransport final : public ClientTransport {
  mutable std::mutex mutex;
  std::shared_ptr<rtc::PeerConnection> peer;
  std::shared_ptr<rtc::DataChannel> channel;
  std::shared_ptr<rtc::DataChannel> bulk_channel;
  std::deque<ReceivedPacket> inbox;
  std::string error;
  bool connected = false, connecting = false;

public:
  ~DataChannelClientTransport() override;
  bool connect(const std::string &, uint16_t) override;
  void disconnect() override;
  void send(std::vector<char>) override;
  void send(std::vector<char>, TransportLane) override;
  std::vector<ReceivedPacket> poll() override;
  bool isConnected() const override;
  bool isConnecting() const override;
  const std::string &getLastError() const override { return error; }
};

class DataChannelServerTransport final : public ServerTransport {
  struct Peer {
    std::shared_ptr<rtc::PeerConnection> pc;
    std::shared_ptr<rtc::DataChannel> realtime;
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
  void acceptLoop();
  void signalClient(std::intptr_t socket);

public:
  explicit DataChannelServerTransport(uint16_t p) : port(p) {}
  ~DataChannelServerTransport() override { stop(); }
  void start() override;
  void stop() override;
  std::vector<IncomingPacket> poll() override;
  void send(uint32_t, std::vector<char>) override;
  void send(uint32_t, std::vector<char>, TransportLane) override;
  void broadcast(const std::vector<char> &) override;
  void broadcast(const std::vector<char> &, TransportLane) override;
  void broadcastExcept(uint32_t, const std::vector<char> &) override;
  void disconnect(uint32_t) override;
  std::vector<uint32_t> clientIds() override;
  bool isRunning() const override { return running; }
};
#endif
