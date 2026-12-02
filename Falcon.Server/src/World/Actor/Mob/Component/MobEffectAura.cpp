#include "World/Actor/Mob/Component/MobEffectAura.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Definition/EntityFilter.h"
#include "World/Actor/MobEffect.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "World/Actor/Player/ServerPlayer.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <vector>

namespace {
    // a spectator or a dead actor is left alone
    bool canBeAffected(const Actor &actor) {
        if (!actor.isAlive())
            return false;
        const ServerPlayer *player = dynamic_cast<const ServerPlayer *>(&actor);
        return player == nullptr || !player->isSpectator();
    }
}

void MobEffectAura::tick(ServerNetworkHandler &owner, MobActor &mob) {
    const auto *aura = mob._fields<EntityDefinitions::EffectAura>(EntityDefinitions::ComponentId::EffectAura);
    if (aura == nullptr || !aura->mEffect)
        return;

    if (aura->mCooldown != 0) {
        const auto entity = mob.getLevelEntity();
        auto &state = entity ? entity.get_or_emplace<MobEffectAuraStateComponent>() : mob.mDetachedEffectAura;
        const int64_t now = owner.getCurrentTick();
        if (state.mNextTick && now <= *state.mNextTick)
            return;
        state.mNextTick = now + aura->mCooldown;
    }

    const float range = aura->mRange;
    const AxisAlignedBB area = ActorPushSystem::boundingBoxOf(mob).expand(range, range, range);
    std::vector<Actor *> targets;
    Level &level = owner.getLevelFor(mob);
    owner.forEachActorNear(mob.getPosition(), range + mob.getSize().mWidth, [&](ServerActor &actor) {
        if (&actor != &mob && &owner.getLevelFor(actor) == &level
            && area.intersectsWith(ActorPushSystem::boundingBoxOf(actor)))
            targets.push_back(&actor);
    });
    for (auto &entry: owner.getPlayers()) {
        ServerPlayer &player = entry.second;
        if (player.isSpawned() && &owner.getLevelFor(player) == &level
            && area.intersectsWith(ActorPushSystem::boundingBoxOf(player)))
            targets.push_back(&player);
    }

    MobEffectInstance instance;
    instance.mId = *aura->mEffect;
    instance.mDuration = aura->mDuration;
    instance.mAmplifier = 0;
    instance.mAmbient = aura->mAmbient;
    for (Actor *target: targets) {
        if (!canBeAffected(*target))
            continue;
        if (aura->mFilter != nullptr && !EntityFilter::test(*aura->mFilter, owner, mob, target))
            continue;
        const ServerActor *server = dynamic_cast<const ServerActor *>(target);
        if (server != nullptr && server->isInvulnerable())
            continue;
        owner.addEffect(*target, instance);
    }
}
