#ifndef BLOCK_HPP
#define BLOCK_HPP

#include <algorithm>
#include <cstdint>
#include <unordered_map>
#include <climits>
#include <optional>
#include <vector>
#include "Item.hpp"
#include "AssetManager.hpp"
#include "Behavior.hpp"
#include "BlockStates.hpp"
#include "ContentKeys.hpp"

// Forward decls so client-only translation units can include Block.hpp without
// pulling in the whole server-side update pipeline. Concrete type lives in
// BlockUpdate.hpp (BlockUpdateContext) which only server code needs.
struct BlockUpdateContext;

// Cardinal-neighbor IDs supplied to the per-tile rect() so a block can pick a
// variant based on which sides it connects to. See smooth_stone_render_rect
// for the 4-bit connected-texture use case.
struct BlockNeighbors
{
    BlockKey up;
    BlockKey right;
    BlockKey down;
    BlockKey left;
};

struct Block
{
    BlockKey  id = Blocks::Air;
    uint16_t metadata;
};

struct MiningProperties
{
    int mining_resistance;

    ToolProperties desired_tool;
};

struct DropProperties
{
    bool always_drop = false;
    ItemKey drop;

    uint8_t min_amount = 1;
    uint8_t max_amount = 1;

    // Rolled per break: with probability `alternative_drop_chance` the normal
    // drop is replaced by a single `alternative_drop`. 0.0 disables the roll.
    float alternative_drop_chance = 0.0f;
    ItemKey alternative_drop = Items::None;
};

// Shader-side animation descriptor. frame_count == 1 means "no animation";
// Render.cpp's appendQuad packs these into vertex color so the chunk mesh
// stays static even while the GPU shifts U each frame.
struct BlockAnimation
{
    uint8_t  frame_count       = 1;
    uint16_t frame_duration_ms = 200;
};

struct RenderProperties
{
    RuntimeID texture;
    // Blocks that should be treated like this block for connected-texture
    // rendering. Populated from a pack's render.connects_to JSON property.
    std::vector<BlockKey> connects_to;
    std::function<bb::FloatRect(Block block_instance)> render_bounds = [](Block block_instance) -> bb::FloatRect{return {{0.0f, 0.0f}, {0.0f, 0.0f}};};
    std::function<bb::IntRect(Block block_instance, const BlockNeighbors& neighbors)> rect = [](Block, const BlockNeighbors&) -> bb::IntRect{return {{0, 0}, {0, 0}};};
    std::function<BlockAnimation(Block block_instance)> animation = [](Block) -> BlockAnimation { return {}; };
};

// Function-pointer callbacks — not std::function — to keep BlockData trivially
// copyable and the hot propagation path allocation-free. If a future block needs
// stateful logic, the state belongs on BlockEntity, not here.
using OnPlaceFn            = void (*)(BlockUpdateContext&, bb::Vector2i position);
using OnBreakFn            = void (*)(BlockUpdateContext&, bb::Vector2i position);
using OnPostPlacementFn    = void (*)(BlockUpdateContext&, bb::Vector2i position, uint8_t from_direction);
using OnNeighborChangedFn  = void (*)(BlockUpdateContext&, bb::Vector2i position, bb::Vector2i neighbor_position);
using OnScheduledTickFn    = void (*)(BlockUpdateContext&, bb::Vector2i position);
using OnRandomTickFn       = void (*)(BlockUpdateContext&, bb::Vector2i position);

struct BlockUpdateCallbacks
{
    OnPlaceFn           onPlace            = nullptr;
    OnBreakFn           onBreak            = nullptr;
    OnPostPlacementFn   onPostPlacement    = nullptr;
    OnNeighborChangedFn onNeighborChanged  = nullptr;
    OnScheduledTickFn   onScheduledTick    = nullptr;
    OnRandomTickFn      onRandomTick       = nullptr;
};

struct BlockData
{
    bool solid;
    bool transparent;
    bool breakable;

    bool liquid = false;
    float drag = 1.0f;

    float hardness;

    std::optional<RenderProperties> render;
    std::optional<MiningProperties> mining;
    std::optional<DropProperties> drop;

    BlockUpdateCallbacks callbacks{};

    // Declarative counterpart to `callbacks` — Phase 1c JSON will set this
    // and derive the callback pointers; for now vanilla hardcodes both,
    // with `behavior` serving as metadata only.
    BlockBehavior behavior;

    // Mask of directions this block accepts PP from. A seedling only grows if
    // the ground below changes, so its mask would be DIRECTION_MASK_FROM_BELOW.
    // Default: accept from all four.
    uint8_t pp_accept_mask = 0x0F;

    // Extra NC targets beyond immediate neighbors — offsets added to the block's
    // own position. Empty for ordinary blocks; wires/signal-carriers populate it.
    std::vector<bb::Vector2i> extra_nc_offsets;

    // Participates in random ticks (grass spread, plant growth, ice melting).
    // Density is global, controlled by BlockUpdatePipeline::random_ticks_per_chunk.
    bool random_tickable = false;

    // If non-empty, the block directly below must have one of these IDs.
    // Enforced at two layers so plants, torches, etc. need no bespoke code:
    //   - canPlaceBlock() rejects placement when the ground doesn't match.
    //   - BlockUpdatePipeline drops this block when its support disappears.
    std::vector<BlockKey> support_blocks_below;

    // Light behaviour. See LightingSystem.hpp for the model.
    //   light_emission  0..15, 0 = not a source.
    //   light_opacity   0..15. 1 = air-equivalent (one-step attenuation).
    //                   2..14 = translucent, 15 = fully blocking.
    uint8_t light_emission = 0;
    uint8_t light_opacity  = 15;

    // Chunk-mesh lightmap treats this cell as air: the sky-exposure scan
    // ignores it when picking the topmost blocker, and if this cell is itself
    // sky-exposed its lightmap quad is skipped so the sky gradient shows
    // through unchanged. Set for water/lava/fire/air etc. — anything whose
    // visuals should not read as "dark cave air".
    bool lets_light = false;
};

extern std::unordered_map<BlockKey, BlockData> blockDatabase;

inline auto default_render_bounds = [](Block block_instance) -> bb::FloatRect
{
    return {{0.0f, 0.0f}, {1.0f, 1.0f}};
};

inline auto default_render_rect = [](Block block_instance, const BlockNeighbors&) -> bb::IntRect
{
    auto data = blockDatabase[block_instance.id];

    return {{0, 0}, {static_cast<int>(AssetManager::getGameTexture(data.render->texture).getSize().x), static_cast<int>(AssetManager::getGameTexture(data.render->texture).getSize().y)}};
};

inline auto water_render_bounds = [](Block block_instance) -> bb::FloatRect
{
    const uint8_t level = WaterState::unpack(block_instance.metadata).level;
    const uint8_t fill_level = (level == WaterState::SOURCE)
        ? WaterState::FULL
        : std::min(level, WaterState::FULL);
    return {{0.0f, 0.0f}, {1.0f, static_cast<float>(fill_level) / WaterState::FULL}};
};

inline auto water_render_rect = [](Block block_instance, const BlockNeighbors&) -> bb::IntRect
{
    const uint8_t level = WaterState::unpack(block_instance.metadata).level;
    const uint8_t fill_level = (level == WaterState::SOURCE)
        ? WaterState::FULL
        : std::min(level, WaterState::FULL);
    return {{0, 0}, {16, static_cast<int>(16 * fill_level / WaterState::FULL)}};
};

inline auto lava_render_bounds = [](Block block_instance) -> bb::FloatRect
{
    const uint8_t level = LavaState::unpack(block_instance.metadata).level;
    const uint8_t fill_level = (level == LavaState::SOURCE)
        ? LavaState::FULL
        : std::min(level, LavaState::FULL);
    return {{0.0f, 0.0f}, {1.0f, static_cast<float>(fill_level) / LavaState::FULL}};
};

inline auto lava_render_rect = [](Block block_instance, const BlockNeighbors&) -> bb::IntRect
{
    const uint8_t level = LavaState::unpack(block_instance.metadata).level;
    const uint8_t fill_level = (level == LavaState::SOURCE)
        ? LavaState::FULL
        : std::min(level, LavaState::FULL);
    return {{0, 0}, {16, static_cast<int>(16 * fill_level / LavaState::FULL)}};
};

inline auto chest_render_bounds = [](Block block_instance) -> bb::FloatRect
{
    // Open chest is drawn shorter so the lid area appears "lifted" — the
    // client has no second texture, so the state change is conveyed by
    // shrinking the top of the sprite.
    if (ChestState::unpack(block_instance.metadata).open)
    {
        return {{1.0f / 16.0f, 0.0f}, {14.0f / 16.0f, 9.0f / 16.0f}};
    }
    return {{1.0f / 16.0f, 0.0f}, {14.0f / 16.0f, 14.0f / 16.0f}};
};

inline auto chest_render_rect = [](Block block_instance, const BlockNeighbors&) -> bb::IntRect
{
    if (ChestState::unpack(block_instance.metadata).open)
    {
        return {{1, 2}, {14, 9}};
    }
    return {{1, 2}, {14, 14}};
};

// Furnace texture is 48x16: frame 0 (x=0) = idle, frames 1-2 (x=16, x=32) = lit
// cycle. The lit animation is driven on the GPU via the vertex-color channel
// (see BlockAnimation above and Render.cpp::appendQuad).
inline auto furnace_render_bounds = [](Block) -> bb::FloatRect
{
    return {{0.0f, 0.0f}, {1.0f, 1.0f}};
};

inline auto furnace_render_rect = [](Block block_instance, const BlockNeighbors&) -> bb::IntRect
{
    if (FurnaceState::unpack(block_instance.metadata).lit) return {{16, 0}, {16, 16}};
    return {{0, 0}, {16, 16}};
};

inline auto furnace_animation = [](Block block_instance) -> BlockAnimation
{
    if (FurnaceState::unpack(block_instance.metadata).lit) return {2, 400};
    return {1, 0};
};

// Cactus texture is 32x16: body (x=0) and top (x=16). CactusState::is_top is
// baked into metadata when the plant grows so the mesh builder can pick the
// correct half without consulting the world.
inline auto cactus_render_rect = [](Block block_instance, const BlockNeighbors&) -> bb::IntRect
{
    return {{CactusState::unpack(block_instance.metadata).is_top ? 16 : 0, 0}, {16, 16}};
};

// Woodcutter texture is 32x16: two 16x16 frames side by side. The mesh anchors
// at frame 0 and the shader shifts U each tick.
inline auto woodcutter_render_rect = [](Block, const BlockNeighbors&) -> bb::IntRect
{
    return {{0, 0}, {16, 16}};
};

// 4-bit connected-texture pick. The 64x64 source holds 16 16x16 variants in a
// 4x4 grid; the index (8u + 4l + 2d + r) is turned into an (x,y) by stepping
// 16px per tile and wrapping at 64px. "Connected" means the neighbor is the
// same block id (air at the chunk border reads as not connected, which is what
// we want for an exposed face).
inline auto connected_render_rect = [](Block block_instance, const BlockNeighbors& neighbors) -> bb::IntRect
{
    const int u = (neighbors.up    == block_instance.id) ? 1 : 0;
    const int r = (neighbors.right == block_instance.id) ? 1 : 0;
    const int d = (neighbors.down  == block_instance.id) ? 1 : 0;
    const int l = (neighbors.left  == block_instance.id) ? 1 : 0;

    const int offset = (8 * u + 4 * l + 2 * d + r) * 16;
    return {{offset % 64, (offset / 64) * 16}, {16, 16}};
};

inline std::function<bb::IntRect(Block, const BlockNeighbors&)> make_connected_render_rect(std::vector<BlockKey> connects_to)
{
    return [connects_to = std::move(connects_to)](Block block_instance, const BlockNeighbors& neighbors)
    {
        const auto connects = [&](const BlockKey& neighbor)
        {
            return neighbor == block_instance.id
                || std::find(connects_to.begin(), connects_to.end(), neighbor) != connects_to.end();
        };
        const int u = connects(neighbors.up) ? 1 : 0;
        const int r = connects(neighbors.right) ? 1 : 0;
        const int d = connects(neighbors.down) ? 1 : 0;
        const int l = connects(neighbors.left) ? 1 : 0;
        const int offset = (8 * u + 4 * l + 2 * d + r) * 16;
        return bb::IntRect{{offset % 64, (offset / 64) * 16}, {16, 16}};
    };
}

inline std::function<bb::IntRect(Block, const BlockNeighbors&)> make_ruby_wire_render_rect(std::vector<BlockKey> connects_to)
{
    auto connected_rect = make_connected_render_rect(std::move(connects_to));
    return [connected_rect = std::move(connected_rect)](Block block_instance, const BlockNeighbors& neighbors)
    {
        bb::IntRect rect = connected_rect(block_instance, neighbors);
        if (WireState::unpack(block_instance.metadata).powered)
            rect.position.x += 64;
        return rect;
    };
}

inline auto woodcutter_animation = [](Block) -> BlockAnimation
{
    return {2, 400};
};

// Coreheart texture is 64x32 — only the left 32x32 is used, split into four
// 16x16 quadrants. The quadrant is picked from neighbors only (so the group can
// sit at any world position): the TL corner of a 2x2 is the block whose same-id
// neighbors are exactly right+down, TR is left+down, BL is right+up, BR is
// left+up. Anything else — lone block, line, interior of a larger cluster —
// falls back to the top-left quadrant.
inline auto coreheart_render_rect = [](Block block_instance, const BlockNeighbors& neighbors) -> bb::IntRect
{
    const bool u = (neighbors.up    == block_instance.id);
    const bool r = (neighbors.right == block_instance.id);
    const bool d = (neighbors.down  == block_instance.id);
    const bool l = (neighbors.left  == block_instance.id);

    if (r && d && !l && !u) return {{ 0,  0}, {16, 16}};
    if (l && d && !r && !u) return {{16,  0}, {16, 16}};
    if (r && u && !l && !d) return {{ 0, 16}, {16, 16}};
    if (l && u && !r && !d) return {{16, 16}, {16, 16}};

    return {{0, 0}, {16, 16}};
};

// Bulb textures are 32x16: frame 0 (x=0) = off, frame 1 (x=16) = powered.
inline auto output_bulb_render_rect = [](Block block_instance, const BlockNeighbors&) -> bb::IntRect
{
    return {{BulbState::unpack(block_instance.metadata).powered ? 16 : 0, 0}, {16, 16}};
};

inline auto logic_gate_render_rect = [](Block block_instance, const BlockNeighbors&) -> bb::IntRect
{
    return {{GateState::unpack(block_instance.metadata).powered ? 16 : 0, 0}, {16, 16}};
};

inline auto apple_leaves_render_rect = [](Block block_instance, const BlockNeighbors&) -> bb::IntRect
{
    return {{LeafState::unpack(block_instance.metadata).apple ? 16 : 0, 0}, {16, 16}};
};

extern ItemKey blockToItem(BlockKey block);

extern BlockKey itemToBlock(ItemKey item);

class World;

// Consults BlockData::support_blocks_below. Returns true for blocks that
// declare no support requirement, so the caller can use it unconditionally.
extern bool canPlaceBlock(World& world, BlockKey id, bb::Vector2i position);

#endif // BLOCK_HPP
