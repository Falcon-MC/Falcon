#pragma once

#include <cstdint>

// minecraft:teleport's settings stay in the entity definition
struct TeleportComponent {
    // ticks to the next random teleport; 0 at spawn, so the first one comes at once
    int32_t mCountdown = 0;
};
