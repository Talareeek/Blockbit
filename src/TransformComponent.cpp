#include "../include/TransformComponent.hpp"

void TransformComponent::teleport(const bb::Vector2<double>& position, uint64_t tick)
{
    this->position = position;
    render_position = position;
    markModified(tick);
}

void TransformComponent::move(const bb::Vector2<double>& offset, uint64_t tick)
{
    position += offset;
    render_position = position;
    markModified(tick);
}