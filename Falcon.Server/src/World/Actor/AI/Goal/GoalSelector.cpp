#include "World/Actor/AI/Goal/GoalSelector.h"

#include "World/Actor/Mob/MobActor.h"

#include <algorithm>
#include <bit>

void GoalSelector::addGoal(int32_t priority, std::unique_ptr<Goal> goal, const json::Value *component) {
    mKeepsAfloat = mKeepsAfloat || goal->keepsAfloat();
    mGoals.push_back({priority, std::move(goal), component});
}

void GoalSelector::tick(ServerNetworkHandler &owner, MobActor &mob) {
    GoalSelectorSystem::tick(owner, mob, *this);
}

void GoalSelector::tickSteered(ServerNetworkHandler &owner, MobActor &mob) {
    for (auto &entry: mGoals)
        entry.mGoal->tickSteered(owner, mob);
}

void GoalSelectorSystem::tick(ServerNetworkHandler &owner, MobActor &mob, GoalSelector &selector) {
    const bool playingDead = mob.getFlags().get(ActorFlag::PlayingDead);
    if (playingDead)
        selector._stopTargetGoals(owner, mob);
    else
        selector._tickCategory(owner, mob, Goal::Category::Target);

    selector._tickCategory(owner, mob, Goal::Category::Behavior);
    if (!playingDead && mob.getFlags().get(ActorFlag::PlayingDead))
        selector._stopTargetGoals(owner, mob);
}

void GoalSelector::_tickCategory(ServerNetworkHandler &owner, MobActor &mob, Goal::Category category) {
    bool selected = false;
    for (auto &entry: mGoals) {
        if (entry.mGoal->category() != category)
            continue;

        if (entry.mRunning) {
            if (_isCompatible(entry) && entry.mGoal->canContinueToUse(owner, mob))
                continue;
            _stop(owner, mob, entry);
        }
        if (_isCompatible(entry) && entry.mGoal->canUse(owner, mob)) {
            _setRunning(entry, true);
            entry.mPendingStart = true;
            selected = true;
        }
    }

    if (selected) {
        // a goal selected later in insertion order can displace an earlier one before it starts
        for (auto &entry: mGoals) {
            if (entry.mRunning && !_isCompatible(entry))
                _stop(owner, mob, entry);
        }
    }

    for (auto &entry: mGoals) {
        if (entry.mGoal->category() != category)
            continue;

        if (entry.mPendingStart) {
            entry.mGoal->start(owner, mob);
            entry.mPendingStart = false;
        }
        if (entry.mRunning)
            entry.mGoal->tick(owner, mob);
    }
}

void GoalSelector::_stopTargetGoals(ServerNetworkHandler &owner, MobActor &mob) {
    for (auto &entry: mGoals) {
        if (entry.mRunning && entry.mGoal->category() == Goal::Category::Target)
            _stop(owner, mob, entry);
    }
}

void GoalSelector::stopAll(ServerNetworkHandler &owner, MobActor &mob) {
    for (auto &entry: mGoals) {
        if (entry.mRunning)
            _stop(owner, mob, entry);
    }
}

void GoalSelector::clear(ServerNetworkHandler &owner, MobActor &mob) {
    stopAll(owner, mob);
    mGoals.clear();
    mRunningGoals = 0;
    mKeepsAfloat = false;
}

void GoalSelector::rebuild(ServerNetworkHandler &owner, MobActor &mob, GoalSelector next) {
    // a component group change leaves the behaviors it did not touch running: a goal built from the same behavior
    // component with the same mob inputs carries on. Stopping it would drop what it holds, such as the target, whose
    // loss fires on_target_escape: the creeper's fuse group would put itself out
    const bool sameInputs = mBuildInputs == next.mBuildInputs;
    for (auto &old: mGoals) {
        // a goal with its own key carries on whatever the inputs: it changes unrelated groups mid-action
        const auto *key = old.mGoal->getRebuildKey();
        const auto match = std::find_if(next.mGoals.begin(), next.mGoals.end(), [&](const auto &candidate) {
            if (key != nullptr)
                return candidate.mGoal->getRebuildKey() == key;
            return sameInputs && old.mComponent != nullptr && candidate.mComponent == old.mComponent;
        });
        if (match != next.mGoals.end()) {
            match->mGoal = std::move(old.mGoal);
            next._setRunning(*match, old.mRunning);
            match->mPendingStart = old.mPendingStart;
            continue;
        }
        if (old.mRunning)
            old.mGoal->stop(owner, mob);
    }
    *this = std::move(next);
}

bool GoalSelector::_isCompatible(const PrioritizedGoal &candidate) const {
    const auto compatible = [&candidate](const PrioritizedGoal &running) {
        if (&running == &candidate)
            return true;

        if (candidate.mPriority < running.mPriority)
            return running.mGoal->canBeInterrupted();
        return candidate.mGoal->category() != running.mGoal->category()
               || (running.mGoal->getRequiredControlFlags() & candidate.mGoal->getRequiredControlFlags()) == 0;
    };

    // skip inactive goals in insertion order, including when a selector outgrows the mask
    uint64_t active = mRunningGoals;
    while (active != 0) {
        if (!compatible(mGoals[std::countr_zero(active)]))
            return false;
        active &= active - 1;
    }
    for (size_t index = 64; index < mGoals.size(); ++index) {
        const auto &running = mGoals[index];
        if (running.mRunning && !compatible(running))
            return false;
    }
    return true;
}

void GoalSelector::_stop(ServerNetworkHandler &owner, MobActor &mob, PrioritizedGoal &goal) {
    goal.mGoal->stop(owner, mob);
    _setRunning(goal, false);
    goal.mPendingStart = false;
}

void GoalSelector::_setRunning(PrioritizedGoal &goal, bool running) {
    goal.mRunning = running;
    const size_t index = &goal - mGoals.data();
    if (index >= 64)
        return;

    const uint64_t bit = uint64_t{1} << index;
    if (running)
        mRunningGoals |= bit;
    else
        mRunningGoals &= ~bit;
}
