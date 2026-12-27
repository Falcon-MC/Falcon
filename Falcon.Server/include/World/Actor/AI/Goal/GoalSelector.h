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
    // what the behavior goals read from the mob besides their own component: a goal built from the same component
    // with the same inputs is the same goal
    struct BuildInputs {
        float mFollowRange = 0.0f;
        const json::Value *mAttack = nullptr;
        const json::Value *mHome = nullptr;

        bool operator==(const BuildInputs &other) const = default;
    };

    // component: the behavior the goal was built from, if any
    void addGoal(int32_t priority, std::unique_ptr<Goal> goal, const json::Value *component = nullptr);

    void setBuildInputs(const BuildInputs &inputs) {
        mBuildInputs = inputs;
    }

    bool isEmpty() const {
        return mGoals.empty();
    }

    bool keepsAfloat() const {
        return mKeepsAfloat;
    }

    void tick(ServerNetworkHandler &owner, MobActor &mob);

    void tickSteered(ServerNetworkHandler &owner, MobActor &mob);

    void stopAll(ServerNetworkHandler &owner, MobActor &mob);

    void clear(ServerNetworkHandler &owner, MobActor &mob);

    void rebuild(ServerNetworkHandler &owner, MobActor &mob, GoalSelector next);

private:
    friend void GoalSelectorSystem::tick(ServerNetworkHandler &owner, MobActor &mob, GoalSelector &selector);

    struct PrioritizedGoal {
        int32_t mPriority;
        std::unique_ptr<Goal> mGoal;
        const json::Value *mComponent = nullptr;
        bool mRunning = false;
        bool mPendingStart = false;
    };

    void _tickCategory(ServerNetworkHandler &owner, MobActor &mob, Goal::Category category);

    void _stopTargetGoals(ServerNetworkHandler &owner, MobActor &mob);

    bool _isCompatible(const PrioritizedGoal &candidate) const;

    void _stop(ServerNetworkHandler &owner, MobActor &mob, PrioritizedGoal &goal);

    void _setRunning(PrioritizedGoal &goal, bool running);

    std::vector<PrioritizedGoal> mGoals;
    BuildInputs mBuildInputs;
    bool mKeepsAfloat = false;
    uint64_t mRunningGoals = 0;
};
