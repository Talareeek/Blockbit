#ifndef TRANSPORT_LANE_HPP
#define TRANSPORT_LANE_HPP

#include <cstdint>

enum class TransportLane : uint8_t
{
    Realtime = 0,
    Bulk = 1
};

#endif // TRANSPORT_LANE_HPP
