#include "World/Actor/Definition/DefinitionTimer.h"

#include "Core/NBT/Tag.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Actor.h"
#include "World/Actor/Component/TimerComponent.h"
#include "World/Actor/Definition/EntityEvents.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <random>
#include <variant>

namespace {
    const float TICKS_PER_SECOND = 20.0f;
    // the tick of the world the timer runs out on, as the game saves it
    const char *const TAG_TIMER_STAMP = "TimeStamp";
    const char *const TAG_TIMER_EXECUTED = "HasExecuted";

    std::mt19937 &timerRandom() {
        static std::mt19937 generator(std::random_device{}());
        return generator;
    }

    int32_t secondsToTicks(float seconds) {
        return std::max(1, (int32_t) std::lround(seconds * TICKS_PER_SECOND));
    }

    int32_t timerTicks(const EntityDefinitions::Timer &timer) {
        if (!timer.mChoices.empty()) {
            const int64_t total = timer.mChoices.back().mEndWeight;
            if (total == 0)
                return secondsToTicks(timer.mChoices.front().mSeconds);

            const int64_t roll = total <= INT32_MAX
                                 ? std::uniform_int_distribution<int32_t>(0, (int32_t) total - 1)(timerRandom())
                                 : std::uniform_int_distribution<int64_t>(0, total - 1)(timerRandom());
            const auto choice = std::upper_bound(timer.mChoices.begin(), timer.mChoices.end(), roll,
                    [](int64_t value, const auto &entry) { return value < entry.mEndWeight; });
            return secondsToTicks(choice->mSeconds);
        }

        if (timer.mMaximumSeconds <= timer.mMinimumSeconds)
            return secondsToTicks(timer.mMinimumSeconds);
        return secondsToTicks(std::uniform_real_distribution<float>(
                timer.mMinimumSeconds, timer.mMaximumSeconds)(timerRandom()));
    }
}

void DefinitionTimer::tick(ServerNetworkHandler &owner, Actor &actor, entt::handle entity,
                           const EntityDefinitions::Component *source) {
    auto *state = entity.try_get<TimerComponent>();
    if (source == nullptr) {
        if (state != nullptr) {
            state->mSource = nullptr;
            if (!state->mLoaded)
                entity.remove<TimerComponent>();
        }
        return;
    }
    if (state == nullptr)
        state = &entity.emplace<TimerComponent>();

    const auto &timer = *std::get<std::shared_ptr<const EntityDefinitions::Timer>>(source->mFields);
    if (source != state->mSource) {
        state->mSource = source;
        // a loaded timer keeps its saved stamp; any other start rolls a new duration
        if (!state->mLoaded) {
            state->mStamp = owner.getWorldFor(actor).getOverworld().getWorldTick() + timerTicks(timer);
            state->mExecuted = false;
        }
        state->mLoaded = false;
    }
    if (state->mExecuted)
        return;

    // the overworld clock also advances while the actor is outside a ticking chunk
    const int64_t now = owner.getWorldFor(actor).getOverworld().getWorldTick();
    if (now < state->mStamp)
        return;

    if (timer.mLooping)
        state->mStamp = now + timerTicks(timer);
    else
        state->mExecuted = true;

    EntityEvents::fireTrigger(owner, actor, timer.mTrigger);
}

void DefinitionTimer::restart(entt::handle entity) {
    if (auto *timer = entity.try_get<TimerComponent>())
        timer->mSource = nullptr;
}

void DefinitionTimer::save(entt::handle entity, Tag &data) {
    const auto *timer = entity.try_get<TimerComponent>();
    if (timer == nullptr || (timer->mSource == nullptr && !timer->mLoaded))
        return;

    data.putLong(TAG_TIMER_STAMP, timer->mStamp);
    data.putByte(TAG_TIMER_EXECUTED, timer->mExecuted ? 1 : 0);
}

void DefinitionTimer::load(entt::handle entity, const Tag &data) {
    const bool loaded = data.contains(TAG_TIMER_STAMP);
    auto *timer = loaded ? &entity.get_or_emplace<TimerComponent>() : entity.try_get<TimerComponent>();
    if (timer == nullptr)
        return;

    timer->mLoaded = loaded;
    if (loaded) {
        timer->mStamp = data.getLong(TAG_TIMER_STAMP, 0);
        timer->mExecuted = data.getByte(TAG_TIMER_EXECUTED, 0) != 0;
    }
}
