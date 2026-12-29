#ifndef RENDER_HPP
#define RENDER_HPP

#include "World.hpp"
#include "ClientWorld.hpp"

#include "Platform.hpp"
#include <vector>

extern void BuildChunkMesh(ClientWorld& world, int chunk_position);

extern void RenderWorld(ClientWorld& world, const bb::Vector2<double> camera, bb::RenderWindow& window);

// Draws the chunk background layer behind entities and foreground blocks.
extern void RenderWorldBackground(ClientWorld& world, const bb::Vector2<double> camera, bb::RenderWindow& window);

// Draws a solid-color quad over every world cell that is NOT sky-exposed
// (opaque blocks and roofed lets_light tiles), so the screen-space sky and
// stars pass drawn before it is clipped to the "hole" above the terrain.
// Call between renderSunAndMoon and RenderEntities; pass the current sky
// bottom color so the horizon transition stays seamless.
extern void RenderSkyOccluder(ClientWorld& world, const bb::Vector2<double> camera, bb::RenderWindow& window, bb::Color color);

[[deprecated]] extern void RenderBlockOverlay(World& world, const bb::Vector2<double> camera, bb::RenderWindow& window, UUID viewerEntityId);

extern void RenderBlockOutline(World& world, const bb::Vector2<double> camera, const bb::Vector2i block, UUID viewerEntityId, bb::RenderWindow& window);

extern void RenderEntityHitboxes(World& world, const bb::Vector2<double> camera, bb::RenderWindow& window);

// Draws blue hitboxes at the authoritative/client-side TransformComponent::position
// of player-controlled entities, ignoring the interpolated render_position.
extern void RenderPlayerHitboxesClientPosition(World& world, const bb::Vector2<double> camera, bb::RenderWindow& window);

extern void RenderChunkBorders(const bb::Vector2<double> camera, bb::RenderWindow& window);

// Draws resultant force, acceleration, and velocity vectors as colored arrows
// anchored at each entity's center. Reads PhysicsComponent::last_force
// (preserved copy taken before the per-tick reset) so the force arrow stays
// visible between ticks instead of collapsing to zero.
extern void RenderPhysicsVectors(World& world, const bb::Vector2<double> camera, bb::RenderWindow& window);

extern void RenderBorder(const bb::Vector2<double> camera, float view_scale, bb::RenderWindow& window);

extern void RenderBlockDestruction(World& world, bb::Vector2<double> camera, bb::RenderWindow& window);

extern void RenderLightRays(World& world, bb::RenderWindow& window);

extern bb::Color lerpColor(bb::Color a, bb::Color b, float t);

extern bb::Texture generateBackground();

extern std::pair<bb::Color, bb::Color> getSkyGradient(float t);

// Same curve as getSkyGradient but tinted toward a stormy gray by
// rain_intensity, and darker still by thunder_intensity. Both are 0..1 and are
// smoothed on the client — a flat flag->color mapping would pop.
extern std::pair<bb::Color, bb::Color> getSkyGradientWeathered(float t, float rain_intensity, float thunder_intensity);

extern void renderSky(bb::RenderContext& target, bb::Color top, bb::Color bottom);

// Draws batched rain/snow quads inside a cylinder around the camera. Reads
// chunks straight from world (via getBlock) to find the top opaque block per
// column so drops clip at roofs instead of falling through them. Biome of the
// column decides between rain and snow. intensity scalars gate both the drop
// count and alpha, so a 0 intensity costs almost nothing.
extern void renderPrecipitation(ClientWorld& world, bb::Vector2<double> camera,
                                float rain_intensity, float thunder_intensity,
                                bb::RenderWindow& window);

// Scans the world for entities carrying LightningBoltComponent and draws a
// procedural zigzag per strike. Alpha follows each bolt's remaining lifetime
// so it fades out before the server deletes the entity.
extern void renderLightningEntities(World& world, bb::Vector2<double> camera, bb::RenderWindow& window);

// Fullscreen white overlay used for a lightning strike flash. intensity is
// 0..1; decayed on the client. Called once per frame when the flash timer is
// above zero.
extern void renderLightningFlash(float intensity, bb::RenderContext& target);

// phase is a normalized sun phase in [0, 1): 0=midnight, 0.25=sunrise,
// 0.5=noon, 0.75=sunset. Compute with GameCommon::solarPhase so sunrise /
// sunset slide with the season.
extern void renderSunAndMoon(float phase, bb::RenderWindow& window);

extern void renderStars(float phase, bb::RenderWindow& window);

extern bb::Vector2i getMouseBlockPosition(bb::Vector2<double> camera, const bb::RenderWindow& window);

extern bb::Vector2<double> getMouseWorldPosition(bb::Vector2<double> camera, const bb::RenderWindow& window);

extern bb::Vector2f getSunWorldPosition(const World& world, bb::Vector2f cameraCenter);

extern void renderUIBackground(bb::FloatRect bounds, bb::RenderContext& target);

// render_tick is the fractional server-tick index the client wants to display.
// Compute it as (latest_tick + time_since_snapshot/tick_step) - interpolation_delay_ticks
// so the view interpolates continuously between snapshots instead of only
// stepping forward when a new snapshot arrives.
extern void NetworkInterpolationSystem(World& world, double render_tick);

extern void renderItemInfo(bb::Vector2f position, const ItemStack& item, bb::RenderContext& target);

extern bb::Color getRarityColor(ItemRarity rarity);

struct BarData
{
    int max;
    int value;
    bb::Color primary_color;
    bb::Color secondary_color;
};

extern void renderBar(int max, int value, bb::Color primary_color, bb::Color secondary_color, bb::FloatRect bounds, bb::RenderContext& target);

extern void renderBars(const std::vector<BarData>& bars, bb::Vector2f position, bb::RenderContext& target);

extern void renderHotbar(std::array<ItemStack, 9> items, uint8_t selected_slot, bb::RenderContext& target);

extern void RenderMinimap(ClientWorld& world, bb::Vector2<double> camera, bb::RenderContext& target);

void renderVector(bb::Vector2f beginning, bb::Vector2f end, float thickness, bb::Color color, bb::RenderContext& target);

#endif // RENDER_HPP
