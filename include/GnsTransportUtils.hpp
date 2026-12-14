#ifndef GNS_TRANSPORT_UTILS_HPP
#define GNS_TRANSPORT_UTILS_HPP

#include "TransportLane.hpp"
#include "Packet.hpp"

#include <steam/isteamnetworkingsockets.h>
#include <steam/isteamnetworkingutils.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <iostream>
#include <limits>
#include <mutex>
#include <thread>
#include <vector>

inline bool configureGnsConnection(HSteamNetConnection connection)
{
    // Keep GNS's documented default queue bound. We pace against it instead
    // of enlarging the reliable-send buffer and adding queueing latency.
    constexpr int32_t send_buffer_size = 512 * 1024;
    if (!SteamNetworkingUtils()->SetConnectionConfigValueInt32(
            connection, k_ESteamNetworkingConfig_SendBufferSize, send_buffer_size))
    {
        std::cerr << "[GNS] failed to configure send buffer size\n";
        return false;
    }

    // The library's default minimum is 256 KiB/s, which is below the
    // server's ~390 KiB/s snapshot stream at 120 Hz.
    constexpr int32_t send_rate_min = 1024 * 1024;
    constexpr int32_t send_rate_max = 100 * 1024 * 1024;

    if (!SteamNetworkingUtils()->SetConnectionConfigValueInt32(
            connection, k_ESteamNetworkingConfig_SendRateMin, send_rate_min))
    {
        std::cerr << "[GNS] failed to configure minimum send rate\n";
        return false;
    }

    if (!SteamNetworkingUtils()->SetConnectionConfigValueInt32(
            connection, k_ESteamNetworkingConfig_SendRateMax, send_rate_max))
    {
        std::cerr << "[GNS] failed to configure maximum send rate\n";
        return false;
    }

    // Share bandwidth so realtime traffic is favored without starving chunk delivery.
    constexpr int priorities[] = {0, 0};
    constexpr uint16 weights[] = {4, 1};
    const EResult result = SteamNetworkingSockets()->ConfigureConnectionLanes(
        connection, 2, priorities, weights);
    if (result != k_EResultOK)
    {
        std::cerr << "[GNS] ConfigureConnectionLanes failed: "
                  << static_cast<int>(result) << '\n';
        return false;
    }

    return true;
}

inline std::mutex& gnsConnectionSendMutex(HSteamNetConnection connection)
{
    static std::array<std::mutex, 256> mutexes;
    return mutexes[static_cast<std::size_t>(connection) % mutexes.size()];
}

inline void sendGnsMessage(
    HSteamNetConnection connection,
    const std::vector<char>& buffer,
    TransportLane lane)
{
    if (buffer.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
    {
        std::cerr << "[GNS] refusing oversized message (" << buffer.size() << " bytes)\n";
        return;
    }

    // GNS rejects sends once its reliable queue reaches SendBufferSize
    // (512 KiB). Stop adding data before that hard limit; if a single message
    // needs more room, wait for the queue to drain rather than dropping it.
    constexpr int send_buffer_limit = 512 * 1024;
    constexpr int send_buffer_high_water = 384 * 1024;
    if (buffer.size() > static_cast<std::size_t>(send_buffer_limit))
    {
        std::cerr << "[GNS] message exceeds reliable send buffer: "
                  << buffer.size() << " bytes\n";
        return;
    }

    // Serialize the queue check and enqueue for this connection. The GNS API
    // itself is thread-safe, but separate callers must not race past our
    // application-level high-water mark.
    std::lock_guard<std::mutex> send_lock(gnsConnectionSendMutex(connection));

    SteamNetworkingMessage_t* message =
        SteamNetworkingUtils()->AllocateMessage(static_cast<int>(buffer.size()));
    if (!message)
    {
        std::cerr << "[GNS] failed to allocate outgoing message\n";
        return;
    }

    if (!buffer.empty())
        std::memcpy(message->m_pData, buffer.data(), buffer.size());
    message->m_cbSize = static_cast<int>(buffer.size());
    message->m_conn = connection;
    message->m_nFlags =
        k_nSteamNetworkingSend_Reliable | k_nSteamNetworkingSend_NoNagle;
    message->m_idxLane = static_cast<int>(lane);

    for (;;)
    {
        SteamNetConnectionRealTimeStatus_t status{};
        const EResult status_result =
            SteamNetworkingSockets()->GetConnectionRealTimeStatus(
                connection, &status, 0, nullptr);
        if (status_result != k_EResultOK)
        {
            std::cerr << "[GNS] failed to query outgoing queue: "
                      << static_cast<int>(status_result) << '\n';
            message->Release();
            return;
        }

        // GNS's SendBufferSize applies to data not yet put on the wire;
        // sent-but-unacked bytes do not consume that queue.
        const int outstanding = std::max(status.m_cbPendingReliable, 0);
        const int message_size = static_cast<int>(buffer.size());
        const bool exceeds_high_water =
            outstanding > 0 &&
            outstanding + message_size > send_buffer_high_water;
        if (exceeds_high_water)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            continue;
        }

        int64 message_number_or_result = 0;
        SteamNetworkingMessage_t* messages[] = {message};
        SteamNetworkingSockets()->SendMessages(
            1, messages, &message_number_or_result, false);
        if (message_number_or_result >= 0)
            return;

        const int result = static_cast<int>(-message_number_or_result);
        if (result != k_EResultLimitExceeded)
        {
            std::cerr << "[GNS] send failed with result " << result << '\n';
            message->Release();
            return;
        }

        // bDeleteFailedMessages=false leaves ownership with us. Retry after
        // GNS has drained some of the reliable queue instead of discarding it.
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

#endif // GNS_TRANSPORT_UTILS_HPP
