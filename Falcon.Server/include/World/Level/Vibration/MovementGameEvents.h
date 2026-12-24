#pragma once

#include <cstdint>

class Actor;
class ServerNetworkHandler;

// the game's movement tracking: entity_move on land, swim in water, flap for the fliers, once a tick
namespace MovementGameEvents {
    // each step adds the move times this, the height only while the actor can climb or swim
    constexpr float DISTANCE_SCALE = 3.0f;
    constexpr int64_t FLAP_INTERVAL_TICKS = 10;

    void track(ServerNetworkHandler &owner, Actor &actor);
}
