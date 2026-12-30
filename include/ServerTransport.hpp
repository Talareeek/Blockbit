#ifndef SERVER_TRANSPORT_HPP
#define SERVER_TRANSPORT_HPP

#include "TransportPacket.hpp"
#include "TransportLane.hpp"

#include <vector>
#include <string>
#include <cstdint>
#include <utility>

class ServerTransport
{
public:

    virtual ~ServerTransport() = default;

    virtual void start() = 0;
    virtual void stop() = 0;

    virtual std::vector<IncomingPacket> poll() = 0;

    // Returns true when the packet was accepted by the transport (enqueued on
    // the wire). False means the caller must not treat the send as delivered
    // (for example a dropped realtime snapshot due to backpressure, or an
    // oversized packet rejected before it reached the data channel).
    virtual bool send(uint32_t clientId, std::vector<char> buf) = 0;
    virtual bool send(uint32_t clientId, std::vector<char> buf, TransportLane /*lane*/)
    {
        return send(clientId, std::move(buf));
    }
    virtual bool broadcast(const std::vector<char>& buf) = 0;
    virtual bool broadcast(const std::vector<char>& buf, TransportLane /*lane*/)
    {
        return broadcast(buf);
    }
    virtual bool broadcastExcept(uint32_t clientId, const std::vector<char>& buf) = 0;
    virtual bool broadcastExcept(uint32_t clientId, const std::vector<char>& buf, TransportLane /*lane*/)
    {
        return broadcastExcept(clientId, buf);
    }

    virtual void disconnect(uint32_t clientId) = 0;

    // Reason-carrying variant. Transports that can deliver a disconnect reason
    // on the wire should override; the default falls through to the plain
    // disconnect since GameServer already pushes a ChatMessagePacket with the
    // reason right before calling this.
    virtual void disconnect(uint32_t clientId, const std::wstring& /*reason*/)
    {
        disconnect(clientId);
    }

    virtual std::vector<uint32_t> clientIds() = 0;

    virtual bool isRunning() const = 0;
};

#endif // SERVER_TRANSPORT_HPP
