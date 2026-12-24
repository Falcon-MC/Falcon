#include "World/Actor/Mob/Component/MobAnger.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Component/AngryComponent.h"
#include "World/Actor/Definition/EntityEvents.h"
#include "World/Actor/Definition/EntityFilter.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/ActorPushSystem.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <algorithm>
#include <memory>
#include <random>
#include <string>
#include <variant>
#include <vector>

namespace {
    using Angry = EntityDefinitions::Angry;
    using ComponentId = EntityDefinitions::ComponentId;
    const char *const FRIENDLY_ANGER_COMPONENT = "minecraft:on_friendly_anger";
    const int32_t TICKS_PER_SECOND = 20;
    // a hit given or taken calls the others on the tick after it at the latest
    const int64_t RECENT_HIT_TICKS = 2;

    std::mt19937 &angerRandom() {
        static std::mt19937 generator(std::random_device{}());
        return generator;
    }

    int32_t durationTicks(const Angry &angry) {
        const int32_t delta = std::max(0, angry.mDurationDelta);
        const int32_t offset = std::uniform_int_distribution<int32_t>(-delta, delta)(angerRandom());
        return (angry.mDuration + offset) * TICKS_PER_SECOND;
    }

    int32_t soundTicks(const Angry &angry) {
        const float share = std::uniform_real_distribution<float>(0.0f, 1.0f)(angerRandom());
        return (int32_t) ((angry.mMinimumSoundSeconds
                           + (angry.mMaximumSoundSeconds - angry.mMinimumSoundSeconds) * share)
                          * (float) TICKS_PER_SECOND);
    }

    int64_t ownerOf(const Actor &actor) {
        return actor.hasKind<MobFlagComponent>() ? static_cast<const MobActor &>(actor).getOwnerId()
                                                 : MobActor::NO_OWNER;
    }

    // the families asked for; the mobs of its own type without any
    bool answersTo(const Angry &angry, const MobActor &mob, const MobActor &ally) {
        if (angry.mBroadcastTargets.empty())
            return ally.getTypeId() == mob.getTypeId();
        return std::any_of(angry.mBroadcastTargets.begin(), angry.mBroadcastTargets.end(),
                           [&ally](const std::string &family) { return EntityFilter::hasFamily(ally, family); });
    }

    void setAngryFlag(ServerNetworkHandler &owner, MobActor &mob, bool angry) {
        if (mob.getFlags().get(ActorFlag::Angry) == angry)
            return;

        mob.getFlags().set(ActorFlag::Angry, angry);
        owner.syncActorFlags(mob);
    }
}

void MobAnger::tick(ServerNetworkHandler &owner, MobActor &mob) {
    const auto *source = mob._component(ComponentId::Angry);
    if (source == nullptr) {
        if (mob._entity().all_of<AngryComponent>()) {
            mob._entity().remove<AngryComponent>();
            setAngryFlag(owner, mob, false);
        }
        return;
    }

    const Angry &angry = *std::get<std::shared_ptr<const Angry>>(source->mFields);
    auto &state = mob._entity().get_or_emplace<AngryComponent>();
    if (state.mSource != source->mJson) {
        state = AngryComponent();
        state.mSource = source->mJson;
        state.mDuration = durationTicks(angry);
    }

    if (!_isWorthIt(owner, angry, mob, mob, _targetOf(owner, mob))) {
        _calm(owner, mob, angry);
        return;
    }
    setAngryFlag(owner, mob, true);

    const int64_t now = owner.getCurrentTick();
    const bool calls = (angry.mBroadcasts && !state.mHasBroadcast)
                       || (angry.mBroadcastsWhenAttacked && now - mob.getLastHurtTick() < RECENT_HIT_TICKS)
                       || (angry.mBroadcastsOnAttack && now - mob.getLastHurtMobTick() < RECENT_HIT_TICKS);
    if (calls && (angry.mBroadcastsWhenDying || mob.isAlive())) {
        state.mHasBroadcast = true;
        _broadcast(owner, mob, angry);
    }

    // the events of the others can have moved the mob, and its state, to another registry
    auto *current = mob._entity().try_get<AngryComponent>();
    if (current == nullptr || current->mDuration < 0)
        return;
    if (current->mDuration-- <= 1) {
        _calm(owner, mob, angry);
        return;
    }
    if (!angry.mSound.empty() && current->mNextSoundTick < now) {
        current->mNextSoundTick = now + soundTicks(angry);
        mob.playDefinitionSound(owner, angry.mSound);
    }
}

void MobAnger::restart(MobActor &mob) {
    const auto *source = mob._component(ComponentId::Angry);
    auto *state = mob._entity().try_get<AngryComponent>();
    if (source != nullptr && state != nullptr && state->mSource == source->mJson)
        state->mDuration = durationTicks(*std::get<std::shared_ptr<const Angry>>(source->mFields));
}

bool MobAnger::_isWorthIt(ServerNetworkHandler &owner, const Angry &angry, const MobActor &mob, const MobActor &ally,
                          const Actor *target) {
    if (target == nullptr)
        return angry.mFilter == nullptr;
    if (target == &ally || !ally.canTarget(*target)
        || (angry.mFilter != nullptr && !EntityFilter::test(*angry.mFilter, owner, mob, target)))
        return false;

    // pets of one owner leave each other alone
    if (ally.getOwnerId() != MobActor::NO_OWNER)
        return ownerOf(*target) != ally.getOwnerId() && ownerOf(*target) != mob.getOwnerId();
    // the mobs called go for a player on any difficulty
    return &ally != &mob || !target->isPlayer() || owner.getProperties().getDifficulty() != Difficulty::Peaceful;
}

Actor *MobAnger::_targetOf(ServerNetworkHandler &owner, const MobActor &mob) {
    return mob.mTargetRuntimeId == 0 ? nullptr : MobActor::findActor(owner, mob.mTargetRuntimeId);
}

void MobAnger::_calm(ServerNetworkHandler &owner, MobActor &mob, const Angry &angry) {
    setAngryFlag(owner, mob, false);
    mob.clearTarget();
    EntityEvents::fireTrigger(owner, mob, angry.mCalmEvent);
    // its event usually takes the component away: the next anger starts afresh
    if (mob._component(ComponentId::Angry) == nullptr)
        mob._entity().remove<AngryComponent>();
}

void MobAnger::_broadcast(ServerNetworkHandler &owner, MobActor &mob, const Angry &angry) {
    if (_targetOf(owner, mob) == nullptr && mob.getLastHurtBy() != 0)
        mob.setTarget(owner, mob.getLastHurtBy());
    const Actor *target = _targetOf(owner, mob);
    if (target == nullptr)
        return;

    const uint64_t targetId = target->getRuntimeId();
    const float range = (float) angry.mBroadcastRange;
    const AxisAlignedBB area = ActorPushSystem::boundingBoxOf(mob).expand(range, range, range);
    // the ids first: turning one runs its events, which can remove others
    std::vector<uint64_t> allies;
    owner.forEachActorNear(mob.getPosition(), range + mob.getSize().mWidth, [&](ServerActor &actor) {
        if (&actor == &mob || !actor.hasKind<MobFlagComponent>() || !actor.isAlive() || !actor.sharesLevelWith(mob))
            return;
        const auto &ally = static_cast<const MobActor &>(actor);
        // one that already goes for something is left to it
        if (ally.isTamed() || _targetOf(owner, ally) != nullptr || !answersTo(angry, mob, ally)
            || !area.intersectsWith(ActorPushSystem::boundingBoxOf(actor), 0.0f)
            || !_isWorthIt(owner, angry, mob, ally, target)
            || (angry.mBroadcastFilter != nullptr && !EntityFilter::test(*angry.mBroadcastFilter, owner, ally, &mob)))
            return;
        allies.push_back(ally.getRuntimeId());
    });

    for (const uint64_t id: allies) {
        auto *ally = dynamic_cast<MobActor *>(MobActor::findActor(owner, id));
        if (ally != nullptr && ally->setTarget(owner, targetId))
            EntityEvents::fireTrigger(owner, *ally, ally->getComponent(FRIENDLY_ANGER_COMPONENT), &mob);
    }
}
