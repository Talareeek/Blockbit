#include "../include/TransformComponent.hpp"

void TransformComponent::teleport(const bb::Vector2<double>& position)
{
    this->position = position;
    render_position = position;
    dirty = true;
}

void TransformComponent::move(const bb::Vector2<double>& offset)
{
    position += offset;
    render_position = position;
    dirty = true;
}