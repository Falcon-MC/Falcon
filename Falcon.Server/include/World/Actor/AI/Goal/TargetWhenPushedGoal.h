#pragma once

#include "World/Actor/AI/Goal/Goal.h"
#include "World/Actor/Definition/EntityFilter.h"

#include <vector>

// minecraft:behavior.target_when_pushed: an iron golem may turn on the monster that bumps into it
class TargetWhenPushedGoal : public Goal {
public:
    TargetWhenPushedGoal(float percentChance, std::vector<CompiledEntityFilter> filters);

    // never runs: a push is answered at once and the target is left to the other goals
    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;

private:
    float mPercentChance;
    std::vector<CompiledEntityFilter> mFilters;
};
