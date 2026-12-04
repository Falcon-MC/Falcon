#pragma once

#include <cstdint>
#include <memory>

struct ActorCombatComponent {
    struct State {
        int mFireTicks = 0;
        bool mIsDead = false;
        bool mHandledBySculkCatalyst = false;
        int64_t mFreezingBlockTick = -1;
        int mNoDamageTicks = 0;
        int mSpawnInvulnerabilityTicks = 0;
        int mAttackTime = 0;
        float mLastDamageAmount = 0.0f;
        bool mKnockbackOverride = false;
        bool mKnockbackOverrideUsed = false;
        float mKnockbackHorizontal = 0.0f;
        float mKnockbackVertical = 0.0f;
    };

    std::shared_ptr<State> mState;
};
