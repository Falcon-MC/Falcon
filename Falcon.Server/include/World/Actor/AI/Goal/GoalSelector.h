#pragma once

#include "World/Actor/AI/Goal/Goal.h"

#include <cstdint>
#include <memory>
#include <vector>

class GoalSelector;

namespace GoalSelectorSystem {
    void tick(ServerNetworkHandler &owner, MobActor &mob, GoalSelector &selector);
}

class GoalSelector {
public:
    void addGoal(int32_t priority, std::unique_ptr<Goal> goal);

    bool isEmpty() const {
        return mGoals.empty();
    }

    bool keepsAfloat() const {
        return mKeepsAfloat;
    }

    void tick(ServerNetworkHandler &owner, MobActor &mob);

    void stopAll(ServerNetworkHandler &owner, MobActor &mob);

    void clear(ServerNetworkHandler &owner, MobActor &mob);

    void rebuild(ServerNetworkHandler &owner, MobActor &mob, GoalSelector next);

private:
    friend void GoalSelectorSystem::tick(ServerNetworkHandler &owner, MobActor &mob, GoalSelector &selector);

    struct PrioritizedGoal {
        int32_t mPriority;
        std::unique_ptr<Goal> mGoal;
        bool mRunning = false;
        bool mPendingStart = false;
    };

    void _tickCategory(ServerNetworkHandler &owner, MobActor &mob, Goal::Category category);

    void _stopTargetGoals(ServerNetworkHandler &owner, MobActor &mob);

    bool _isCompatible(const PrioritizedGoal &candidate) const;

    static void _stop(ServerNetworkHandler &owner, MobActor &mob, PrioritizedGoal &goal);

    std::vector<PrioritizedGoal> mGoals;
    bool mKeepsAfloat = false;
};
