#include "World/Actor/Definition/LookedAtSensor.h"

#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Definition/EntityEvents.h"
#include "World/Actor/Definition/EntityFilter.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "Core/Math/MathConstants.h"
#include "World/Level/Explosion.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Movement/MovementConstants.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <cmath>
#include <random>

namespace {
    using LookedAt = EntityDefinitions::LookedAt;
    using MovementPhysics::PLAYER_EYE_HEIGHT;
    const double SIGHT_STEP = 0.25;
    const float MOB_EYE_RATIO = 0.85f;
    const float TICKS_PER_SECOND = 20.0f;
    const char *const LOOKED_AT_SOUND = "stare";

    int32_t cooldownTicks(const LookedAt &sensor) {
        static std::mt19937 random{std::random_device{}()};
        const float share = std::uniform_real_distribution<float>(0.0f, 1.0f)(random);
        return (int32_t) ((sensor.mMinimumCooldown + (sensor.mMaximumCooldown - sensor.mMinimumCooldown) * share)
                          * TICKS_PER_SECOND);
    }

    bool canSee(Level &level, const Vector3f &eye, const Vector3f &direction, const Vector3f &point,
                float tolerance, bool scaleByDistance) {
        const float dx = point.x - eye.x;
        const float dy = point.y - eye.y;
        const float dz = point.z - eye.z;
        const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (distance <= 0.0f)
            return true;

        const float dot = (dx * direction.x + dy * direction.y + dz * direction.z) / distance;
        const float threshold = 1.0f - (scaleByDistance ? tolerance / distance : tolerance);
        if (dot <= threshold)
            return false;

        return !Explosion::isRayCollidingWithBlocks(level, eye.x, eye.y, eye.z, point.x, point.y, point.z, SIGHT_STEP);
    }

    bool isLookingAt(Level &level, const MobActor &mob, const Actor &looker, float eyeHeight, const LookedAt &sensor) {
        const Vector3f rotation = looker.getRotation();
        const float pitch = rotation.x * MathConstants::DEGREES_TO_RADIANS_F;
        const float yaw = (looker.isPlayer() ? rotation.y : rotation.z) * MathConstants::DEGREES_TO_RADIANS_F;
        const Vector3f direction(-std::sin(yaw) * std::cos(pitch), -std::sin(pitch), std::cos(yaw) * std::cos(pitch));
        const Vector3f feet = looker.getPosition();
        const Vector3f eye(feet.x, feet.y + eyeHeight, feet.z);

        const Vector3f position = mob.getPosition();
        const float height = mob.getSize().mHeight;
        for (const auto &location: sensor.mLocations) {
            const float offset = height * location.mHeightRatio + location.mOffset;
            if (canSee(level, eye, direction, Vector3f(position.x, position.y + offset, position.z), sensor.mTolerance,
                       sensor.mScaleByDistance))
                return true;
        }
        return false;
    }

    Actor *findLooker(ServerNetworkHandler &owner, MobActor &mob, const LookedAt &sensor) {
        Level &level = owner.getLevelFor(mob);
        Actor *nearest = nullptr;
        float nearestDistance = sensor.mRadiusSquared;
        const auto consider = [&](Actor &actor, float eyeHeight) {
            if (!mob.canTarget(actor))
                return;

            const float distance = mob.distanceSquaredTo(actor);
            if (distance > nearestDistance || (nearest != nullptr && distance == nearestDistance))
                return;
            if (sensor.mFilter != nullptr && !EntityFilter::test(*sensor.mFilter, owner, mob, &actor))
                return;
            if (!isLookingAt(level, mob, actor, eyeHeight, sensor))
                return;

            nearest = &actor;
            nearestDistance = distance;
        };

        owner.forEachPlayerNear(mob.getPosition(), sensor.mRadius,
                                [&](ServerPlayer &player) { consider(player, PLAYER_EYE_HEIGHT); });
        if (!sensor.mPlayersOnly) {
            owner.forEachActorNear(mob.getPosition(), sensor.mRadius, [&](ServerActor &actor) {
                if (actor.hasKind<MobFlagComponent>())
                    consider(actor, actor.getSize().mHeight * MOB_EYE_RATIO);
            });
        }
        return nearest;
    }
}

void LookedAtSensor::tick(ServerNetworkHandler &owner, MobActor &mob) {
    const auto *source = mob._component(EntityDefinitions::ComponentId::LookedAt);
    const entt::handle entity = mob._entity();
    if (source == nullptr) {
        entity.remove<LookedAtComponent>();
        return;
    }

    auto *current = entity.try_get<LookedAtComponent>();
    if (current == nullptr || current->mSource != source->mJson) {
        current = &entity.emplace_or_replace<LookedAtComponent>();
        current->mSource = source->mJson;
    }

    if (current->mCooldown > 0) {
        --current->mCooldown;
        return;
    }

    const auto &sensor = *std::get<std::shared_ptr<const LookedAt>>(source->mFields);
    const bool hasTarget = mob.getTarget(owner) != nullptr;
    if (hasTarget && sensor.mSetTarget == LookedAt::SetTarget::OnceAndStop)
        return;

    const Actor *looker = findLooker(owner, mob, sensor);
    if (looker == nullptr) {
        current->mLookTicks = 0;
        EntityEvents::fireTrigger(owner, mob, sensor.mNotLookedAtEvent);
        return;
    }
    if (current->mLookTicks < sensor.mMinimumTicks && ++current->mLookTicks < sensor.mMinimumTicks)
        return;

    // before the callbacks: targeting can move the mob, and this state with it, to another registry
    current->mLookTicks = 0;
    current->mCooldown = cooldownTicks(sensor);
    if (!hasTarget && sensor.mSetTarget != LookedAt::SetTarget::Never)
        mob.setTarget(owner, looker->getRuntimeId());
    // the event knows no other actor
    EntityEvents::fireTrigger(owner, mob, sensor.mLookedAtEvent);
    mob.playDefinitionSound(owner, LOOKED_AT_SOUND);
}
