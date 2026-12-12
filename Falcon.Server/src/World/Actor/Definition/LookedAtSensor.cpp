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
#include <unordered_map>

namespace {
    using LookedAt = EntityDefinitions::LookedAt;
    using MovementPhysics::PLAYER_EYE_HEIGHT;
    const double SIGHT_STEP = 0.25;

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

    bool isLookingAt(Level &level, const MobActor &mob, const ServerPlayer &player, const LookedAt &sensor) {
        const Vector3f &rotation = player.getRotation();
        const float pitch = rotation.x * MathConstants::DEGREES_TO_RADIANS_F;
        const float yaw = rotation.y * MathConstants::DEGREES_TO_RADIANS_F;
        const Vector3f direction(-std::sin(yaw) * std::cos(pitch), -std::sin(pitch), std::cos(yaw) * std::cos(pitch));
        const Vector3f feet = player.getPosition();
        const Vector3f eye(feet.x, feet.y + PLAYER_EYE_HEIGHT, feet.z);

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

    ServerPlayer *findLooker(ServerNetworkHandler &owner, MobActor &mob, const LookedAt &sensor,
                             LookedAtComponent &state) {
        Level &level = owner.getLevelFor(mob);
        std::unordered_map<uint64_t, int32_t> lookTicks;
        ServerPlayer *nearest = nullptr;
        float nearestDistance = sensor.mRadiusSquared;
        owner.forEachPlayerNear(mob.getPosition(), sensor.mRadius, [&](ServerPlayer &player) {
            if (!mob.canTarget(player))
                return;

            const float distance = mob.distanceSquaredTo(player);
            if (distance > sensor.mRadiusSquared)
                return;

            if (sensor.mFilter != nullptr && !EntityFilter::test(*sensor.mFilter, owner, mob, &player))
                return;

            if (!isLookingAt(level, mob, player, sensor))
                return;

            if (sensor.mMinimumTicks > 0) {
                const auto previous = state.mLookTicks.find(player.getRuntimeId());
                const int32_t ticks = (previous == state.mLookTicks.end() ? 0 : previous->second) + sensor.mInterval;
                lookTicks[player.getRuntimeId()] = ticks;
                if (ticks < sensor.mMinimumTicks)
                    return;
            }

            if (nearest == nullptr || distance < nearestDistance) {
                nearest = &player;
                nearestDistance = distance;
            }
        });

        state.mLookTicks.swap(lookTicks);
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

    const int64_t now = owner.getCurrentTick();
    if (now < current->mNextScanTick)
        return;

    const auto &sensor = *std::get<std::shared_ptr<const LookedAt>>(source->mFields);
    current->mNextScanTick = now + sensor.mInterval;
    if (current->mStopped) {
        if (mob.getTarget(owner) != nullptr)
            return;
        current->mStopped = false;
    }

    ServerPlayer *looker = findLooker(owner, mob, sensor, *current);
    if (looker == nullptr) {
        EntityEvents::fireTrigger(owner, mob, sensor.mNotLookedAtEvent);
        return;
    }

    if (sensor.mSetTarget != LookedAt::SetTarget::Never) {
        if (mob.getTarget(owner) == nullptr)
            mob.setTarget(owner, looker->getRuntimeId());

        // targeting can transfer the mob and move the sensor state to another registry
        auto *state = mob._entity().try_get<LookedAtComponent>();
        if (state != nullptr && state->mSource == source->mJson)
            state->mStopped = sensor.mSetTarget == LookedAt::SetTarget::OnceAndStop;
    }

    EntityEvents::fireTrigger(owner, mob, sensor.mLookedAtEvent, looker);
}
