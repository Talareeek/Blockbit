#include "../include/CompositeServerTransport.hpp"

#include <iterator>

void CompositeServerTransport::add(std::unique_ptr<ServerTransport> transport)
{
    transports.push_back(std::move(transport));
}

void CompositeServerTransport::start()
{
    for (auto& transport : transports) transport->start();
}

void CompositeServerTransport::stop()
{
    for (auto& transport : transports) transport->stop();
}

std::vector<IncomingPacket> CompositeServerTransport::poll()
{
    std::vector<IncomingPacket> combined;
    for (auto& transport : transports)
    {
        auto packets = transport->poll();
        combined.insert(combined.end(),
            std::make_move_iterator(packets.begin()),
            std::make_move_iterator(packets.end()));
    }
    return combined;
}

bool CompositeServerTransport::send(uint32_t client_id, std::vector<char> buffer)
{
    bool delivered = false;
    for (auto& transport : transports)
    {
        std::vector<char> copy = buffer;
        if (transport->send(client_id, std::move(copy)))
            delivered = true;
    }
    return delivered;
}

bool CompositeServerTransport::send(
    uint32_t client_id, std::vector<char> buffer, TransportLane lane)
{
    bool delivered = false;
    for (auto& transport : transports)
    {
        std::vector<char> copy = buffer;
        if (transport->send(client_id, std::move(copy), lane))
            delivered = true;
    }
    return delivered;
}

bool CompositeServerTransport::broadcast(const std::vector<char>& buffer)
{
    bool delivered = false;
    for (auto& transport : transports)
    {
        if (transport->broadcast(buffer))
            delivered = true;
    }
    return delivered;
}

bool CompositeServerTransport::broadcast(
    const std::vector<char>& buffer, TransportLane lane)
{
    bool delivered = false;
    for (auto& transport : transports)
    {
        if (transport->broadcast(buffer, lane))
            delivered = true;
    }
    return delivered;
}

bool CompositeServerTransport::broadcastExcept(uint32_t client_id, const std::vector<char>& buffer)
{
    return broadcastExcept(client_id, buffer, TransportLane::Realtime);
}

bool CompositeServerTransport::broadcastExcept(
    uint32_t client_id, const std::vector<char>& buffer, TransportLane lane)
{
    bool delivered = false;
    for (auto& transport : transports)
    {
        if (transport->broadcastExcept(client_id, buffer, lane))
            delivered = true;
    }
    return delivered;
}

void CompositeServerTransport::disconnect(uint32_t client_id)
{
    for (auto& transport : transports) transport->disconnect(client_id);
}

std::vector<uint32_t> CompositeServerTransport::clientIds()
{
    std::vector<uint32_t> combined;
    for (auto& transport : transports)
    {
        auto ids = transport->clientIds();
        combined.insert(combined.end(), ids.begin(), ids.end());
    }
    return combined;
}

bool CompositeServerTransport::isRunning() const
{
    for (auto& transport : transports)
    {
        if (!transport->isRunning()) return false;
    }
    return true;
}
