#pragma once

#include "Core/Math/Vector3i.h"

#include <cstdint>
#include <unordered_map>
#include <unordered_set>

class Level;
class LevelChunk;

// block changes the sky light has not followed yet
struct SkyLightQueue {
    // column to its height before the first change
    std::unordered_map<int64_t, int32_t> mHeights;
    std::unordered_set<int64_t> mBlocks;

    bool empty() const {
        return mHeights.empty() && mBlocks.empty();
    }
};

// whole chunks lit on the chunk workers; single block changes relit incrementally on the main thread
class LightSystem {
public:
    static constexpr int MAX_LIGHT = 15;

    static void computeHeightmap(LevelChunk &chunk);

    static void updateHeightAt(LevelChunk &chunk, int x, int z);

    // a resident chunk of the level: light flows in from its neighbours and out to those lit before it
    static void computeSkyLight(Level &level, LevelChunk &chunk);

    static void computeBlockLight(LevelChunk &chunk);

    // the height at once, the sky light with the next updateSkyLight
    static void relightColumn(LevelChunk &chunk, int x, int z, SkyLightQueue &pending);

    static void updateSkyLight(Level &level, SkyLightQueue &pending);

    static void updateBlockLight(Level &level, std::unordered_set<int64_t> &pending);

    // how bright the game finds a block, 0 to 1: a curve over the light level, not its fifteenths
    static float brightnessAt(Level &level, const Vector3i &position);

    static int64_t packPosition(int32_t x, int32_t y, int32_t z);

    static int32_t calculateSkyLightSubtracted(const Level &level, bool includeWeather = true);

    static float calculateCelestialAngle(int64_t time);
};
