#ifndef TRANSPORT_LANE_HPP
#define TRANSPORT_LANE_HPP

#include <cstdint>

enum class TransportLane : uint8_t
{
    // Unreliable, unordered stream used for frequent state snapshots.
    Realtime = 0,
    // Reliable, ordered stream used for player input, snapshots ACKs,
    // simulation control packets and UI/view traffic. Keeping this off the
    // realtime stream means a dropped snapshot cannot stall or reorder input.
    Control = 1,
    // Reliable, ordered stream used for bulk transfers such as chunks and
    // block updates.
    Bulk = 2
};

#endif // TRANSPORT_LANE_HPP
