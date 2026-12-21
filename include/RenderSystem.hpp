#ifndef RENDER_SYSTEM_HPP
#define RENDER_SYSTEM_HPP

#include "Entity.hpp"

#include "Platform.hpp"
#include <vector>

class World;

extern float worldToScreenY(float worldY, float unit_size, float windowHeight);

float screenToWorldY(float screenY, float unit_size, float windowHeight);

extern void RenderEntities(World& world, const bb::Vector2<double> camera, bb::RenderWindow& window,
                           bool render_player_names);

#endif // RENDER_SYSTEM_HPP