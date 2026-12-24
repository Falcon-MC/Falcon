#pragma once

#include "Core/Math/Vector3f.h"

#include <cstdint>
#include <optional>

class Level;
class ServerNetworkHandler;
class ServerPlayer;

// one wandering trader at a time comes to the players of the overworld
class WanderingTraderSchedule {
public:
    void tick(ServerNetworkHandler &owner, Level &level);

private:
    void _load(Level &level);

    void _save(Level &level) const;

    // by the bell of a village close to the player, else rarely in the wild around it
    static std::optional<Vector3f> _findPlace(Level &level, const ServerPlayer &player);

    bool mLoaded = false;
    int64_t mNextCheckTick = 0;
    bool mSpawning = false;
    int32_t mDaysSinceLastSpawn = 0;
    int64_t mTraderId = NO_TRADER;

    static constexpr int64_t NO_TRADER = -1;
};
