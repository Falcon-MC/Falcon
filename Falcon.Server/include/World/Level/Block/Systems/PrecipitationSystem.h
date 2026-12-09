#pragma once

#include "Core/Math/Vector3i.h"

class Level;
class LevelChunk;
class ServerNetworkHandler;

class PrecipitationSystem {
public:
    static void tick(ServerNetworkHandler &owner, Level &level);

    static bool isCold(Level &level, const Vector3i &position);

    // the biome's temperature at the block is above the snow line: false when the biome is unknown
    static bool isWarm(Level &level, const Vector3i &position);

    // snow, not rain, falls on this block of a precipitation biome while the level rains
    static bool isSnowingOn(Level &level, const Vector3i &position);

    // the biome's snow_accumulation minimum at the block, in layers
    static int getSnowAccumulationMinimum(Level &level, const Vector3i &position);

    // the biome's snow_accumulation maximum at the block, in layers: 0 leaves the column free
    static int getSnowAccumulationMaximum(Level &level, const Vector3i &position);

    // rain, not snow, falls on this block of a rain biome while the level rains
    static bool isRainingOn(Level &level, const Vector3i &position);

    // falling snow settles on top of this block
    static bool canHoldSnow(Level &level, const Vector3i &below);

    // the layers the block holds once falling snow adds one there; false where it can't
    static bool snowLayersAfter(Level &level, const Vector3i &position, int &layers);

private:
    static void tickColumn(Level &level, const LevelChunk &chunk, int32_t x, int32_t z);

    static bool shouldFreeze(Level &level, const Vector3i &position);

    static void addSnow(Level &level, const Vector3i &position);
};
