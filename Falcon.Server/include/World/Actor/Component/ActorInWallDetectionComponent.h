#pragma once

#include <cstdint>

// on mobs and players while their breathing point is in a wall; the game keeps it on every mob
struct ActorInWallDetectionComponent {
    int32_t mTicksInWall = 0;
};
