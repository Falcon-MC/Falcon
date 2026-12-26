#pragma once

#include "Core/Math/Vector3i.h"

class OverworldClimate;

// the column the game starts a new overworld at: the nearest to (0, 0) with the climate of dry land, away from
// the coasts and the rivers
class OverworldSpawnSearch {
public:
    // in blocks, z as y
    static Vector2i find(const OverworldClimate &climate);
};
