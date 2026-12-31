#include "World/Actor/Mob/Component/MobAreaAttack.h"

#include "World/Actor/Component/AreaAttackComponent.h"
#include "World/Actor/ActorDamageSource.h"
#include "World/Actor/DamageCause.h"
#include "World/Actor/Definition/EntityFilter.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "Network/ServerNetworkHandler.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <vector>

namespace {
    const char *const AREA_ATTACK_COMPONENT = "minecraft:area_attack";
    const char *const DEFAULT_CAUSE = "entity_attack";
    const char *const GENERIC_DEATH = "death.attack.generic";
    const float TICKS_PER_SECOND = 20.0f;
    // reach of the actor index around the attacker, past its own box
    const float SEARCH_MARGIN = 4.0f;
    // the game drops expired cooldowns every 1200 ticks, staggered by the attacker id
    const int64_t COOLDOWN_PURGE_INTERVAL = 1200;

    float numberIn(const json::Value &component, const char *key, float fallback) {
        const json::Value *value = component.get(key);
        return value == nullptr ? fallback : (float) value->number(fallback);
    }

    AreaAttackComponent read(const json::Value &component) {
        AreaAttackComponent state;
        state.mSource = &component;
        state.mRange = numberIn(component, "damage_range", state.mRange);
        // the integer damage per tick, as a float
        state.mDamage = (float) (int32_t) numberIn(component, "damage_per_tick", state.mDamage);
        state.mCooldownTicks = (int64_t) (numberIn(component, "damage_cooldown", 0.0f) * TICKS_PER_SECOND);

        const json::Value *cause = component.get("cause");
        state.mCause = cause == nullptr ? DEFAULT_CAUSE : cause->string();
        const json::Value *message = component.get("death_message_override");
        const char *causeKey = DamageCause::findDeathMessageKey(state.mCause);
        state.mDeathMessageKey = message != nullptr && message->isString() ? message->mString
                                 : causeKey != nullptr                     ? causeKey
                                                                           : GENERIC_DEATH;

        const json::Value *useSelf = component.get("use_self_as_damage_source");
        state.mSelfAsSource = useSelf != nullptr && useSelf->boolean(false);
        state.mFilter = component.get("entity_filter");
        return state;
    }
}

void MobAreaAttack::tick(ServerNetworkHandler &owner, MobActor &mob) {
    const json::Value *component = mob.getComponent(AREA_ATTACK_COMPONENT);
    const entt::handle entity = mob._entity();
    if (component == nullptr) {
        entity.remove<AreaAttackComponent>();
        return;
    }
    auto *state = entity.try_get<AreaAttackComponent>();
    if (state == nullptr || state->mSource != component)
        state = &entity.emplace_or_replace<AreaAttackComponent>(read(*component));
    if (!mob.isAlive() || mob.isExpired())
        return;

    const int64_t tick = owner.getCurrentTick();
    auto &cooldowns = state->mCooldowns;
    if (!cooldowns.empty() && (tick + mob.getUniqueId()) % COOLDOWN_PURGE_INTERVAL == 0) {
        for (auto it = cooldowns.begin(); it != cooldowns.end();)
            it = it->second <= tick ? cooldowns.erase(it) : std::next(it);
    }

    const float range = state->mRange;
    const AxisAlignedBB box = ActorPushSystem::boundingBoxOf(mob).expand(range, range, range);
    std::vector<Actor *> targets;
    owner.forEachActorNear(mob.getPosition(), mob.getSize().mWidth + range + SEARCH_MARGIN, [&](ServerActor &other) {
        if (&other != &mob && other.isAlive() && !other.isProjectile() && other.sharesLevelWith(mob)
            && ActorPushSystem::boundingBoxOf(other).intersectsWith(box))
            targets.push_back(&other);
    });
    for (auto &entry: owner.getPlayers()) {
        ServerPlayer &player = entry.second;
        if (player.isSpawned() && !player.isDead() && player.sharesLevelWith(mob)
            && ActorPushSystem::boundingBoxOf(player).intersectsWith(box))
            targets.push_back(&player);
    }

    for (Actor *target: targets)
        _attack(owner, mob, *target);
}

void MobAreaAttack::_attack(ServerNetworkHandler &owner, MobActor &mob, Actor &target) {
    // looked up for each target: the events of a hit can move the mob, and its state, to another registry
    auto &state = mob._entity().get<AreaAttackComponent>();
    if (state.mFilter != nullptr && !EntityFilter::test(*state.mFilter, owner, mob, &target))
        return;

    if (state.mCooldownTicks > 0) {
        const int64_t tick = owner.getCurrentTick();
        const auto found = state.mCooldowns.find(target.getUniqueId());
        if (found != state.mCooldowns.end() && tick < found->second)
            return;
        state.mCooldowns[target.getUniqueId()] = tick + state.mCooldownTicks;
    }

    ActorDamageSource source = state.mSelfAsSource
                                       ? ActorDamageSource::attack(state.mDeathMessageKey, target.getName(), mob,
                                                                   mob.getName(), mob.getPosition())
                                       : ActorDamageSource::environment(state.mDeathMessageKey, target.getName());
    source.withCause(state.mCause);

    if (ServerPlayer *player = dynamic_cast<ServerPlayer *>(&target)) {
        owner.hurt(*player, state.mDamage, source);
        return;
    }
    if (ServerActor *actor = dynamic_cast<ServerActor *>(&target))
        owner.damageActor(*actor, state.mDamage, source);
}
