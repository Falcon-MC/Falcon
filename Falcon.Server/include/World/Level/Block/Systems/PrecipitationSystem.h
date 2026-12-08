#pragma once

#include "Core/Math/Vector3i.h"

class Level;
class LevelChunk;
class ServerNetworkHandler;

class PrecipitationSystem {
public:
    static void tick(ServerNetworkHandler &owner, Level &level);

    static bool isCold(Level &level, const Vector3i &position);

    // rain, not snow, falls on this block of a rain biome while the level rains
    static bool isRainingOn(Level &level, const Vector3i &position);

    // falling snow settles on top of this block
    static bool canHoldSnow(Level &level, const Vector3i &below);

private:
    static void tickColumn(Level &level, const LevelChunk &chunk, int32_t x, int32_t z);

    static bool shouldFreeze(Level &level, const Vector3i &position);

    static bool shouldSnow(Level &level, const Vector3i &position);

    static bool shouldSnowlog(Level &level, const Vector3i &position);
};
