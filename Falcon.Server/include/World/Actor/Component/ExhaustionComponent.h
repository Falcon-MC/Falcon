#pragma once

// what each action costs in food exhaustion: minecraft:exhaustion_values of the player's definition, whose vanilla
// values are the defaults here; nothing in the game reads its damage value
struct ExhaustionComponent {
    static constexpr bool in_place_delete = true;

    float mHeal = 6.0f;
    float mJump = 0.05f;
    float mSprintJump = 0.2f;
    float mMine = 0.005f;
    float mAttack = 0.1f;
    // per block
    float mWalk = 0.0f;
    float mSprint = 0.1f;
    float mSwim = 0.01f;
    // per level of the enchantment
    float mLunge = 4.0f;
};
