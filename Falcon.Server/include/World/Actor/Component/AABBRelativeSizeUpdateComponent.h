#pragma once

// points of a mob as shares of its box, ahead by its width and up by its height: OffsetsComponent follows its size
struct AABBRelativeSizeUpdateComponent {
    float mHeadAhead = 0.0f;
    float mHeadUp = 0.85f;
    // where it breathes and looks from
    float mBreathingAhead = 0.0f;
    float mBreathingUp = 0.9f;
};

// the game's animal class and most of the mobs built on it
inline constexpr AABBRelativeSizeUpdateComponent ANIMAL_POINTS{0.85f, 0.85f, 0.0f, 0.85f};
