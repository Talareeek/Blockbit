#ifndef INPUT_HPP
#define INPUT_HPP

#include "UUID.hpp"

#include "Platform.hpp"

#include <cstdint>
#include <variant>
#include <vector>

namespace sf { class Event; class RenderWindow; }
class World;

enum class InputType
{
    MOVE,
    JUMP,

    ATTACK_START,
    ATTACK_STOP,

    USE_START,
    USE_STOP,

    DROP,
    CHANGE_SLOT,

    OPEN_INVENTORY
};

struct ChangeSlotData
{
    bool scroll;
    int8_t value;
};

struct MoveData
{
    bb::Vector2<double> direction;
    bool sprint = false;
};

struct Input
{
    InputType type;

    std::variant<std::monostate, bb::Vector2<double>, uint8_t, bool, ChangeSlotData, MoveData> value;
};

std::vector<Input> getInputs(const World& world, bb::Vector2<double> camera, const bb::RenderWindow& window);
std::vector<Input> getInputsFromEvent(const bb::Event& event, bb::Vector2<double> camera, const bb::RenderWindow& window);

void processWorldInputs(World& world, std::vector<Input> inputs, UUID id, uint64_t tick);

// Client-side player prediction. Applies ONLY movement-related inputs
// (MOVE, JUMP) to the local player's physics so motion feels instant;
// server stays authoritative for attack / use / drop / inventory and will
// correct position via the next snapshot.
// dt is the tick step: used to mirror the server-side StaminaSystem so the
// sprint-latch gate (via since_last_drain) stays in sync between snapshots.
void applyLocalPlayerInputPrediction(World& world, const std::vector<Input>& inputs, UUID id, float dt, uint64_t tick);

// Mirrors one tick of StaminaSystem on the client after applyMoveIntent, so
// the sprint latch gate and drain order match the authoritative server tick.
void applyLocalPlayerStaminaPrediction(World& world, UUID id, float dt);

// Applies the player's stored move_intent (last known movement direction +
// sprint flag) as force every tick, regardless of whether a new input batch
// arrived. This is what makes movement smooth under network jitter: the
// server (and the client's prediction) keep executing the player's last
// expressed intent until a new batch changes it. dt is the tick step; used
// to mirror the StaminaSystem sprint-latch gate between snapshots.
void applyMoveIntent(World& world, UUID id, float dt, uint64_t tick);

#endif // INPUT_HPP
