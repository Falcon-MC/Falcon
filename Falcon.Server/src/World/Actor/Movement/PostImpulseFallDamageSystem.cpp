#include "World/Actor/Movement/PostImpulseFallDamageSystem.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/Component/LiquidFlagComponents.h"
#include "World/Actor/Component/PostImpulseFallDamagePreventionComponent.h"
#include "World/Actor/Movement/MovementPhysics.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/Block.h"
#include "World/Level/Level.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <algorithm>
#include <limits>

namespace {
    const float EPSILON = std::numeric_limits<float>::epsilon();
    // a landing in the first two seconds does not end it: another jump goes on from the same height
    const int32_t LEAST_TICKS = 40;

    bool isClimbing(Level &level, const Vector3f &feet) {
        const Block *block = MovementPhysics::blockAt(level, feet.x, feet.y, feet.z);
        return block != nullptr && block->isClimbable();
    }

    // on the ground, or held by something else than the burst
    bool hasSettled(Level &level, const ServerPlayer &player, bool inLiquid) {
        const float velocity = player.hasSimulatedVelocity() ? player.getSimulatedVelocity().y : player.getMotion().y;
        return (player.isOnGround() && velocity <= 0.0f) || (inLiquid && velocity < EPSILON) || player.isRiding()
               || player.getFlags().get(ActorFlag::Gliding) || player.hasEffect(MobEffectId::Levitation)
               || isClimbing(level, player.getPosition());
    }
}

void PostImpulseFallDamageSystem::start(ServerPlayer &player) {
    if (const entt::handle entity = player.getLevelEntity())
        entity.emplace_or_replace<PostImpulseFallDamagePreventionComponent>(player.getPosition().y, 0);
}

float PostImpulseFallDamageSystem::fallDistance(const ServerPlayer &player) {
    const float distance = player.getFallDistance();
    const entt::const_handle entity = player.getLevelEntity();
    const auto *impulse = entity ? entity.try_get<PostImpulseFallDamagePreventionComponent>() : nullptr;
    if (impulse == nullptr)
        return distance;

    return std::clamp(impulse->mStartHeight - player.getPosition().y, 0.0f, std::max(0.0f, distance));
}

void PostImpulseFallDamageSystem::tick(ServerNetworkHandler &owner, ServerPlayer &player) {
    const entt::handle entity = player.getLevelEntity();
    auto *impulse = entity ? entity.try_get<PostImpulseFallDamagePreventionComponent>() : nullptr;
    if (impulse == nullptr)
        return;

    ++impulse->mTicks;
    const bool stands = player.isOnGround() && player.getPosition().y - EPSILON > impulse->mStartHeight;
    const bool over = stands || player.getFlags().get(ActorFlag::Swimming) || player.wasRecentlyTeleported();
    if (over
        || (impulse->mTicks > LEAST_TICKS
            && hasSettled(owner.getLevelFor(player), player,
                          entity.any_of<WasInWaterFlagComponent, WasInLavaFlagComponent>())))
        entity.remove<PostImpulseFallDamagePreventionComponent>();
}
