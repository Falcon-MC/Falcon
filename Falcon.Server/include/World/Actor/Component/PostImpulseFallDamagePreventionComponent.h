#pragma once

#include <cstdint>

// on a player a wind burst threw without hurting its fall
struct PostImpulseFallDamagePreventionComponent {
    // of the feet as the burst threw it: only what it falls below that hurts
    float mStartHeight = 0.0f;
    int32_t mTicks = 0;
};
