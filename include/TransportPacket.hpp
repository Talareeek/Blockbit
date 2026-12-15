#ifndef TRANSPORT_PACKET_HPP
#define TRANSPORT_PACKET_HPP

#include "Packet.hpp"

#include <cstdint>
#include <vector>

struct ReceivedPacket
{
    PacketType type;
    std::vector<char> payload;
};

struct IncomingPacket
{
    uint32_t clientId;
    PacketType type;
    std::vector<char> payload;
};

#endif // TRANSPORT_PACKET_HPP
