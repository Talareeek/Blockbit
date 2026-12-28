#ifndef CLIENT_TRANSPORT_HPP
#define CLIENT_TRANSPORT_HPP

#include "TransportPacket.hpp"
#include "TransportLane.hpp"

#include <vector>
#include <string>
#include <cstdint>
#include <utility>

class ClientTransport
{
public:

    virtual ~ClientTransport() = default;

    virtual bool connect(const std::string& host, uint16_t port) = 0;
    virtual void disconnect() = 0;

    virtual void send(std::vector<char> buf) = 0;
    virtual void send(std::vector<char> buf, TransportLane /*lane*/)
    {
        send(std::move(buf));
    }
    virtual std::vector<ReceivedPacket> poll() = 0;

    virtual bool isConnected() const = 0;

    virtual bool isConnecting() const { return false; }

    virtual const std::string& getLastError() const = 0;
};

#endif // CLIENT_TRANSPORT_HPP
