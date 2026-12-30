#include "../include/LoopbackServerTransport.hpp"

#include <algorithm>
#include <stdexcept>

namespace
{
    void splitPacketBuffer(const std::vector<char>& buf, PacketType& outType, std::vector<char>& outPayload)
    {
        if (buf.empty())
            throw std::runtime_error("LoopbackTransport: empty packet buffer");

        outType    = static_cast<PacketType>(static_cast<uint8_t>(buf[0]));
        outPayload.assign(buf.begin() + 1, buf.end());
    }

    bool rollProbability(std::mt19937& rng, double probability)
    {
        if (probability <= 0.0) return false;
        if (probability >= 1.0) return true;
        std::uniform_real_distribution<double> dist(0.0, 1.0);
        return dist(rng) < probability;
    }

    void enqueueToClientLocked(LoopbackChannel& channel,
                               ReceivedPacket packet,
                               TransportLane lane)
    {
        if (!channel.clientConnected) return;

        if (lane != TransportLane::Realtime || !channel.simulation.enabled)
        {
            channel.toClient.push_back(std::move(packet));
            return;
        }

        auto& sim = channel.simulation;
        ++channel.send_sequence;

        if (sim.drop_next_realtime_packets > 0)
        {
            --sim.drop_next_realtime_packets;
            return;
        }
        if (sim.delay_next_realtime_packets > 0)
        {
            --sim.delay_next_realtime_packets;
            const uint32_t max_delay = std::max<uint32_t>(1, sim.max_delay_packets);
            std::uniform_int_distribution<uint32_t> delay_dist(1, max_delay);
            const uint32_t delay = delay_dist(channel.rng);
            channel.delayedToClient.push_back(
                LoopbackDelayedPacket{channel.send_sequence + delay, std::move(packet)});
            return;
        }

        if (rollProbability(channel.rng, sim.realtime_drop_probability))
        {
            // Handed to the network successfully; the receiver simply never
            // sees it. Server snapshot state must recover from the missing ACK.
            return;
        }

        if (sim.max_delay_packets > 0 &&
            rollProbability(channel.rng, sim.realtime_delay_probability))
        {
            std::uniform_int_distribution<uint32_t> delay_dist(1, sim.max_delay_packets);
            const uint32_t delay = delay_dist(channel.rng);
            channel.delayedToClient.push_back(
                LoopbackDelayedPacket{channel.send_sequence + delay, std::move(packet)});
            return;
        }

        bool duplicate = rollProbability(channel.rng, sim.realtime_duplicate_probability);
        if (sim.duplicate_next_realtime_packets > 0)
        {
            --sim.duplicate_next_realtime_packets;
            duplicate = true;
        }
        channel.toClient.push_back(packet);
        if (duplicate)
            channel.toClient.push_back(std::move(packet));
    }
}

void LoopbackChannel::configureSimulation(const LoopbackSimulationConfig& config)
{
    std::lock_guard<std::mutex> lock(mutex);
    simulation = config;
    rng.seed(config.seed);
    send_sequence = 0;
    delayedToClient.clear();
}

// ----- LoopbackServerTransport -----

LoopbackServerTransport::LoopbackServerTransport(std::shared_ptr<LoopbackChannel> ch)
    : channel(std::move(ch))
{
}

LoopbackServerTransport::~LoopbackServerTransport()
{
    stop();
}

void LoopbackServerTransport::start()
{
    running = true;
}

void LoopbackServerTransport::stop()
{
    running = false;
}

std::vector<IncomingPacket> LoopbackServerTransport::poll()
{
    std::vector<IncomingPacket> out;
    std::lock_guard<std::mutex> lock(channel->mutex);
    out.assign(std::make_move_iterator(channel->toServer.begin()),
               std::make_move_iterator(channel->toServer.end()));
    channel->toServer.clear();
    return out;
}

bool LoopbackServerTransport::send(uint32_t clientId, std::vector<char> buf)
{
    return send(clientId, std::move(buf), TransportLane::Realtime);
}

bool LoopbackServerTransport::send(uint32_t clientId, std::vector<char> buf, TransportLane lane)
{
    if (clientId != LoopbackChannel::LOOPBACK_CLIENT_ID) return false;

    PacketType type;
    std::vector<char> payload;
    splitPacketBuffer(buf, type, payload);

    std::lock_guard<std::mutex> lock(channel->mutex);
    if (!channel->clientConnected) return false;
    enqueueToClientLocked(*channel, ReceivedPacket{type, std::move(payload)}, lane);
    return true;
}

bool LoopbackServerTransport::broadcast(const std::vector<char>& buf)
{
    return broadcast(buf, TransportLane::Realtime);
}

bool LoopbackServerTransport::broadcast(const std::vector<char>& buf, TransportLane lane)
{
    PacketType type;
    std::vector<char> payload;
    splitPacketBuffer(buf, type, payload);

    std::lock_guard<std::mutex> lock(channel->mutex);
    if (!channel->clientConnected) return false;
    enqueueToClientLocked(*channel, ReceivedPacket{type, std::move(payload)}, lane);
    return true;
}

bool LoopbackServerTransport::broadcastExcept(uint32_t clientId, const std::vector<char>& buf)
{
    return broadcastExcept(clientId, buf, TransportLane::Realtime);
}

bool LoopbackServerTransport::broadcastExcept(uint32_t clientId, const std::vector<char>& buf,
                                              TransportLane lane)
{
    if (clientId == LoopbackChannel::LOOPBACK_CLIENT_ID) return true;
    return broadcast(buf, lane);
}

void LoopbackServerTransport::disconnect(uint32_t clientId)
{
    if (clientId != LoopbackChannel::LOOPBACK_CLIENT_ID) return;

    std::lock_guard<std::mutex> lock(channel->mutex);
    channel->clientConnected = false;
    channel->toClient.clear();
    channel->delayedToClient.clear();
}

std::vector<uint32_t> LoopbackServerTransport::clientIds()
{
    std::lock_guard<std::mutex> lock(channel->mutex);
    if (!channel->clientConnected) return {};
    return {LoopbackChannel::LOOPBACK_CLIENT_ID};
}

bool LoopbackServerTransport::isRunning() const
{
    return running;
}

// ----- LoopbackClientTransport -----

LoopbackClientTransport::LoopbackClientTransport(std::shared_ptr<LoopbackChannel> ch)
    : channel(std::move(ch))
{
}

LoopbackClientTransport::~LoopbackClientTransport()
{
    disconnect();
}

bool LoopbackClientTransport::connect(const std::string& /*host*/, uint16_t /*port*/)
{
    std::lock_guard<std::mutex> lock(channel->mutex);
    channel->clientConnected = true;
    connected = true;
    last_error.clear();
    return true;
}

void LoopbackClientTransport::disconnect()
{
    std::lock_guard<std::mutex> lock(channel->mutex);
    channel->clientConnected = false;
    channel->toClient.clear();
    channel->delayedToClient.clear();
    connected = false;
}

bool LoopbackClientTransport::send(std::vector<char> buf)
{
    return send(std::move(buf), TransportLane::Control);
}

bool LoopbackClientTransport::send(std::vector<char> buf, TransportLane /*lane*/)
{
    if (!connected) return false;

    PacketType type;
    std::vector<char> payload;
    splitPacketBuffer(buf, type, payload);

    std::lock_guard<std::mutex> lock(channel->mutex);
    if (!channel->clientConnected) return false;
    channel->toServer.push_back(IncomingPacket{
        LoopbackChannel::LOOPBACK_CLIENT_ID,
        type,
        std::move(payload)
    });
    return true;
}

std::vector<ReceivedPacket> LoopbackClientTransport::poll()
{
    std::vector<ReceivedPacket> out;
    std::lock_guard<std::mutex> lock(channel->mutex);

    // Release delayed realtime packets after the already-queued newer ones so
    // the client observes out-of-order arrivals (and can drop stale snapshots).
    for (auto it = channel->delayedToClient.begin(); it != channel->delayedToClient.end();)
    {
        if (it->due_sequence <= channel->send_sequence)
        {
            channel->toClient.push_back(std::move(it->packet));
            it = channel->delayedToClient.erase(it);
        }
        else
        {
            ++it;
        }
    }

    out.assign(std::make_move_iterator(channel->toClient.begin()),
               std::make_move_iterator(channel->toClient.end()));
    channel->toClient.clear();
    return out;
}

bool LoopbackClientTransport::isConnected() const
{
    return connected;
}

const std::string& LoopbackClientTransport::getLastError() const
{
    return last_error;
}

// ----- factory -----

LoopbackPair makeLoopbackPair()
{
    auto channel = std::make_shared<LoopbackChannel>();
    return LoopbackPair{
        std::make_unique<LoopbackServerTransport>(channel),
        std::make_unique<LoopbackClientTransport>(channel),
        channel
    };
}
