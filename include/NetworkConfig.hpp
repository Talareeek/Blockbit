#ifndef NETWORK_CONFIG_HPP
#define NETWORK_CONFIG_HPP

#include "Settings.hpp"

#include <rtc/configuration.hpp>

#include <algorithm>
#include <cctype>
#include <iostream>
#include <string>

// Shared payload limits for the WebRTC data channel backends. SCTP message
// size is negotiated per peer; 256 KiB is the portable browser-safe ceiling.
inline constexpr std::size_t BLOCKBIT_MAX_NETWORK_PACKET_BYTES = 256 * 1024;

inline constexpr std::size_t BLOCKBIT_REALTIME_BUFFER_LIMIT_BYTES = 128 * 1024;
inline constexpr std::size_t BLOCKBIT_CONTROL_BUFFER_LIMIT_BYTES  = 2 * 1024 * 1024;
inline constexpr std::size_t BLOCKBIT_BULK_BUFFER_LIMIT_BYTES     = 8 * 1024 * 1024;

inline rtc::Configuration makeRtcConfigurationFromSettings()
{
    rtc::Configuration config;

    if (Settings::network.ice_servers.empty())
        return config;

    for (const auto& entry : Settings::network.ice_servers)
    {
        if (entry.url.empty()) continue;
        try
        {
            rtc::IceServer server(entry.url);
            if (!entry.username.empty())
                server.username = entry.username;
            if (!entry.password.empty())
                server.password = entry.password;
            config.iceServers.push_back(std::move(server));
        }
        catch (const std::exception& e)
        {
            std::cerr << "[Network] ignoring invalid ICE server '" << entry.url
                      << "': " << e.what() << '\n';
        }
    }

    return config;
}

// Builds the signaling WebSocket URL from a user-supplied host/address.
// Accepts an optional ws:// or wss:// prefix. When the browser page is served
// over HTTPS, plain ws:// is upgraded to wss:// to avoid mixed-content blocks.
inline std::string buildSignalingUrl(std::string host, uint16_t signaling_port, bool page_is_secure)
{
    std::string scheme;
    const auto scheme_pos = host.find("://");
    if (scheme_pos != std::string::npos)
    {
        scheme = host.substr(0, scheme_pos);
        host.erase(0, scheme_pos + 3);
        std::transform(scheme.begin(), scheme.end(), scheme.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    }

    while (!host.empty() && host.back() == '/') host.pop_back();

    const bool explicitly_secure = scheme == "wss" || scheme == "https";
    // Browsers block plain ws:// from HTTPS pages as mixed content, so an
    // explicitly requested ws:// is upgraded too when the page is secure.
    const bool use_tls = explicitly_secure || page_is_secure;

    const std::string final_scheme = use_tls ? "wss" : "ws";
    return final_scheme + "://" + host + ":" + std::to_string(signaling_port) + "/client";
}

#endif // NETWORK_CONFIG_HPP
