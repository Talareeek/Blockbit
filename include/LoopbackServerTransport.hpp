#ifndef LOOPBACK_SERVER_TRANSPORT_HPP
#define LOOPBACK_SERVER_TRANSPORT_HPP

#include "ServerTransport.hpp"
#include "ClientTransport.hpp"

#include <deque>
#include <mutex>
#include <memory>
#include <random>
#include <vector>
#include <cstdint>

class LoopbackClientTransport;

// Deterministic fault injection for the in-process loopback link. Only the
// realtime lane is affected, mirroring the unreliable/unordered WebRTC
// channel; Control and Bulk stay reliable and ordered.
struct LoopbackSimulationConfig
{
    bool enabled = false;
    uint32_t seed = 1;

    double realtime_drop_probability = 0.0;
    double realtime_duplicate_probability = 0.0;
    double realtime_delay_probability = 0.0;
    uint32_t max_delay_packets = 0;

    // Deterministic one-shot fault counters for tests (processed before the
    // probabilistic rules, and decremented only for realtime packets).
    uint32_t drop_next_realtime_packets = 0;
    uint32_t duplicate_next_realtime_packets = 0;
    uint32_t delay_next_realtime_packets = 0;
};

struct LoopbackDelayedPacket
{
    uint64_t due_sequence = 0;
    ReceivedPacket packet;
};

class LoopbackChannel
{
public:

    static constexpr uint32_t LOOPBACK_CLIENT_ID = 1;

    std::mutex mutex;
    std::deque<IncomingPacket> toServer;
    std::deque<ReceivedPacket>  toClient;
    std::vector<LoopbackDelayedPacket> delayedToClient;

    LoopbackSimulationConfig simulation;
    std::mt19937 rng{1};
    uint64_t send_sequence = 0;

    bool clientConnected = false;

    void configureSimulation(const LoopbackSimulationConfig& config);
};

class LoopbackServerTransport : public ServerTransport
{
private:

    std::shared_ptr<LoopbackChannel> channel;
    bool running = false;

public:

    explicit LoopbackServerTransport(std::shared_ptr<LoopbackChannel> channel);
    ~LoopbackServerTransport() override;

    void start() override;
    void stop() override;

    std::vector<IncomingPacket> poll() override;

    bool send(uint32_t clientId, std::vector<char> buf) override;
    bool send(uint32_t clientId, std::vector<char> buf, TransportLane lane) override;
    bool broadcast(const std::vector<char>& buf) override;
    bool broadcast(const std::vector<char>& buf, TransportLane lane) override;
    bool broadcastExcept(uint32_t clientId, const std::vector<char>& buf) override;
    bool broadcastExcept(uint32_t clientId, const std::vector<char>& buf, TransportLane lane) override;

    void disconnect(uint32_t clientId) override;

    std::vector<uint32_t> clientIds() override;

    bool isRunning() const override;
};

class LoopbackClientTransport : public ClientTransport
{
private:

    std::shared_ptr<LoopbackChannel> channel;
    bool connected = false;
    std::string last_error;

public:

    explicit LoopbackClientTransport(std::shared_ptr<LoopbackChannel> channel);
    ~LoopbackClientTransport() override;

    bool connect(const std::string& host, uint16_t port) override;
    void disconnect() override;

    bool send(std::vector<char> buf) override;
    bool send(std::vector<char> buf, TransportLane lane) override;
    std::vector<ReceivedPacket> poll() override;

    bool isConnected() const override;
    const std::string& getLastError() const override;
};

struct LoopbackPair
{
    std::unique_ptr<LoopbackServerTransport> serverSide;
    std::unique_ptr<LoopbackClientTransport> clientSide;
    std::shared_ptr<LoopbackChannel> channel;
};

LoopbackPair makeLoopbackPair();

#endif // LOOPBACK_SERVER_TRANSPORT_HPP
