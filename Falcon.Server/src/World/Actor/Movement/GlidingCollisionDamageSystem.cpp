#include "World/Actor/Movement/GlidingCollisionDamageSystem.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/ActorDamageSource.h"
#include "World/Actor/Component/GlidingCollisionDamageComponent.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Level.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

namespace {
    const float DAMAGE_PER_SPEED = 10.0f;
    const float SPARED_DAMAGE = 3.0f;
    const float BIG_DAMAGE = 4.0f;
    const char *const BIG_SOUND = "fall.big";
    const char *const SMALL_SOUND = "fall.small";
}

float GlidingCollisionDamageSystem::damageOf(float speed, float speedLeft) {
    return (speed - speedLeft) * DAMAGE_PER_SPEED - SPARED_DAMAGE;
}

void GlidingCollisionDamageSystem::hitWall(ServerPlayer &player, float speed, float speedLeft) {
    const float damage = damageOf(speed, speedLeft);
    const entt::handle entity = player.getLevelEntity();
    if (damage > 0.0f && entity)
        entity.emplace_or_replace<GlidingCollisionDamageComponent>(damage);
}

void GlidingCollisionDamageSystem::tick(ServerNetworkHandler &owner, ServerPlayer &player) {
    const entt::handle entity = player.getLevelEntity();
    const auto *hit = entity ? entity.try_get<GlidingCollisionDamageComponent>() : nullptr;
    if (hit == nullptr)
        return;

    const float damage = hit->mDamage;
    entity.remove<GlidingCollisionDamageComponent>();
    if (!player.isSpawned() || player.isDead())
        return;

    Vector3f middle = player.getPosition();
    middle.y += player.getPoseHeight() * 0.5f;
    owner.playLevelSound(owner.getLevelFor(player), damage > BIG_DAMAGE ? BIG_SOUND : SMALL_SOUND, middle,
                         player.getIdentifier());
    owner.hurt(player, damage, ActorDamageSource::environment("death.attack.flyIntoWall", player.getName()));
}
