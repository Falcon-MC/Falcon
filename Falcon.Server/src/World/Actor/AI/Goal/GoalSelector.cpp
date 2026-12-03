#include "World/Actor/AI/Goal/GoalSelector.h"

#include "World/Actor/Mob/MobActor.h"

#include <algorithm>

void GoalSelector::addGoal(int32_t priority, std::unique_ptr<Goal> goal) {
    mKeepsAfloat = mKeepsAfloat || goal->keepsAfloat();
    mGoals.push_back({priority, std::move(goal)});
}

void GoalSelector::tick(ServerNetworkHandler &owner, MobActor &mob) {
    GoalSelectorSystem::tick(owner, mob, *this);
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
            entry.mRunning = true;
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
    mKeepsAfloat = false;
}

void GoalSelector::rebuild(ServerNetworkHandler &owner, MobActor &mob, GoalSelector next) {
    // a goal can change unrelated component groups without finishing its current action
    for (auto &old: mGoals) {
        const auto *key = old.mGoal->getRebuildKey();
        if (key != nullptr) {
            const auto match = std::find_if(next.mGoals.begin(), next.mGoals.end(), [key](const auto &candidate) {
                return candidate.mGoal->getRebuildKey() == key;
            });
            if (match != next.mGoals.end()) {
                match->mGoal = std::move(old.mGoal);
                match->mRunning = old.mRunning;
                match->mPendingStart = old.mPendingStart;
                continue;
            }
        }
        if (old.mRunning)
            old.mGoal->stop(owner, mob);
    }
    *this = std::move(next);
}

bool GoalSelector::_isCompatible(const PrioritizedGoal &candidate) const {
    for (const auto &running: mGoals) {
        if (&running == &candidate || !running.mRunning)
            continue;

        if (candidate.mPriority < running.mPriority) {
            if (!running.mGoal->canBeInterrupted())
                return false;
        } else if (candidate.mGoal->category() == running.mGoal->category()
                   && (running.mGoal->getRequiredControlFlags() & candidate.mGoal->getRequiredControlFlags()) != 0) {
            return false;
        }
    }
    return true;
}

void GoalSelector::_stop(ServerNetworkHandler &owner, MobActor &mob, PrioritizedGoal &goal) {
    goal.mGoal->stop(owner, mob);
    goal.mRunning = false;
    goal.mPendingStart = false;
}
