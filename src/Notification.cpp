#include "../include/Notification.hpp"

#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

void Notification::override(const NotificationOverride& update)
{
    if (update.content) content = *update.content;
    if (update.duration) duration = *update.duration;
    if (update.important) important = *update.important;
}

std::vector<char> serializePacket(const NotificationOverridePacket& packet)
{
    PacketWriter writer(PacketType::NotificationOverride);
    writer.write(packet.notification.index);

    writer.write<bool>(packet.notification.content.has_value());
    if (packet.notification.content)
        writer.writeString(*packet.notification.content);

    writer.writeOptional(packet.notification.duration);
    writer.writeOptional(packet.notification.important);
    return writer.release();
}

NotificationOverridePacket deserializeNotificationOverride(PacketReader& reader)
{
    NotificationOverridePacket packet;
    packet.notification.index = reader.read<uint8_t>();

    if (reader.read<bool>())
        packet.notification.content = reader.readString();

    packet.notification.duration = reader.readOptional<float>();
    packet.notification.important = reader.readOptional<bool>();
    return packet;
}

uint8_t NotificationsService::push(Notification notification)
{
    if (!std::isfinite(notification.duration) || notification.duration < 0.0f)
        throw std::invalid_argument("Notification duration must be finite and non-negative");

    for (uint16_t attempt = 0; attempt <= std::numeric_limits<uint8_t>::max(); ++attempt)
    {
        const uint8_t index = next_index++;
        if (!notifications.contains(index))
        {
            notifications.emplace(index, std::move(notification));
            return index;
        }
    }

    throw std::overflow_error("No free notification IDs");
}

void NotificationsService::override(const NotificationOverride& update)
{
    if (!update.content && !update.duration && !update.important)
        throw std::invalid_argument("Notification override has no fields");
    if (update.duration && (!std::isfinite(*update.duration) || *update.duration < 0.0f))
        throw std::invalid_argument("Notification duration must be finite and non-negative");

    notifications.try_emplace(update.index);
    notifications.at(update.index).override(update);
}

void NotificationsService::update(float dt)
{
    if (!std::isfinite(dt) || dt < 0.0f)
        throw std::invalid_argument("Notification update delta must be finite and non-negative");

    for (auto it = notifications.begin(); it != notifications.end();)
    {
        it->second.duration -= dt;
        if (it->second.duration <= 0.0f)
            it = notifications.erase(it);
        else
            ++it;
    }
}

#ifndef HEADLESS_BUILD
std::optional<std::string> ClientNotificationsService::receive(const NotificationOverride& update)
{
    NotificationsService::override(update);
    return update.content;
}
#endif
