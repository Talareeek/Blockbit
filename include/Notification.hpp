#ifndef NOTIFICATION_HPP
#define NOTIFICATION_HPP

#include <string>
#include <optional>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "Packet.hpp"

struct NotificationOverride
{
    uint8_t index;
    std::optional<std::string> content;
    std::optional<float> duration;
    std::optional<bool> important;
};

struct Notification
{
    std::string content;
    float duration = 5.0f;
    bool important = false;

    void override(const NotificationOverride& update);
};

struct NotificationOverridePacket
{
    NotificationOverride notification;
};

std::vector<char> serializePacket(const NotificationOverridePacket& packet);
NotificationOverridePacket deserializeNotificationOverride(PacketReader& reader);

class NotificationsService
{
protected:

    std::unordered_map<uint8_t, Notification> notifications;
    uint8_t next_index = 0;

public:

    virtual uint8_t push(Notification notification);
    virtual void override(const NotificationOverride& update);

    void update(float dt);
};

class ServerNotificationService : public NotificationsService
{
};

#ifndef HEADLESS_BUILD

class ClientNotificationsService : public NotificationsService
{
public:
    std::optional<std::string> receive(const NotificationOverride& update);
    const std::unordered_map<uint8_t, Notification>& active() const { return notifications; }
};

#endif

#endif // NOTIFICATION_HPP
