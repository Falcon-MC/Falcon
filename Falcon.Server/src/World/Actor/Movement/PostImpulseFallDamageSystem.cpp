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

void PostImpulseFallDamageSystem::startAtLowest(ServerPlayer &player) {
    const float height = player.getPosition().y;
    if (const entt::handle entity = player.getLevelEntity())
        entity.emplace_or_replace<PostImpulseFallDamagePreventionComponent>(
                std::min(startHeight(player).value_or(height), height), 0);
}

void PostImpulseFallDamageSystem::stop(ServerPlayer &player) {
    if (const entt::handle entity = player.getLevelEntity())
        entity.remove<PostImpulseFallDamagePreventionComponent>();
}

std::optional<float> PostImpulseFallDamageSystem::startHeight(const ServerPlayer &player) {
    const entt::const_handle entity = player.getLevelEntity();
    const auto *impulse = entity ? entity.try_get<PostImpulseFallDamagePreventionComponent>() : nullptr;
    return impulse == nullptr ? std::nullopt : std::optional(impulse->mStartHeight);
}

float PostImpulseFallDamageSystem::fallDistance(const ServerPlayer &player) {
    const std::optional<float> start = startHeight(player);
    if (!start.has_value())
        return player.getFallDistance();

    // On landing the accumulated distance still ends at the previous airborne position. Measure to the
    // feet now, capped by the latest peak so that water and other fall resets still break the fall.
    const float origin = std::min(*start, player.getHighestPosition());
    return std::max(0.0f, origin - player.getPosition().y);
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
