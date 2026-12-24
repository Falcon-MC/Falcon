#pragma once

// points the game takes on a mob from its box, turned by its head yaw: ahead by the width, up by the height
struct MobOffsets {
    float mHeadAhead = 0.0f;
    float mHeadUp = 0.85f;
    // where it breathes and looks from
    float mBreathingAhead = 0.0f;
    float mBreathingUp = 0.9f;
};

// the game's animal class and most of the mobs built on it
inline constexpr MobOffsets ANIMAL_OFFSETS{0.85f, 0.85f, 0.0f, 0.85f};
