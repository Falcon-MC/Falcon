#include "World/Actor/Definition/KnockbackRules.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Definition/EntityFilter.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "Core/Math/MathConstants.h"
#include "Scripting/Binding/ScriptRaycast.h"
#include "World/Level/Block/LiquidView.h"
#include "World/Level/Level.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>

namespace {
    const char *const APPLY_KNOCKBACK_RULES_COMPONENT = "minecraft:apply_knockback_rules";
    const float EYE_RATIO = 0.85f;
    const float AIM_SIDE = 1.6f;
    const float AIM_CLIMB = 0.8f;

    float numberOr(const json::Value &preset, const char *key, float fallback) {
        const json::Value *value = preset.get(key);
        return value != nullptr && value->isNumber() ? (float) value->number() : fallback;
    }

    // of a preset that gives none: more than the usual push
    const float PRESET_HORIZONTAL_POWER = 1.0f;

    // a projectile has the rules of its base components
    const json::Value *rulesOf(const Actor &attacker) {
        if (const auto *mob = dynamic_cast<const MobActor *>(&attacker))
            return mob->getComponent(APPLY_KNOCKBACK_RULES_COMPONENT);
        if (const auto *player = dynamic_cast<const ServerPlayer *>(&attacker))
            return player->getDefinition().getComponent(APPLY_KNOCKBACK_RULES_COMPONENT);

        const json::Value *definition = EntityDefinitions::find(attacker.getIdentifier());
        const json::Value *components = definition == nullptr ? nullptr : definition->get("components");
        return components == nullptr ? nullptr : components->get(APPLY_KNOCKBACK_RULES_COMPONENT);
    }

    // the sine of the pitch from an eye to a height of the target's axis
    float pitchSineTo(float dx, float dy, float dz) {
        const float length = std::sqrt(dx * dx + dy * dy + dz * dz);
        return length < 0.0001f ? 0.0f : dy / length;
    }

    bool isWaterAt(Level &level, int32_t x, int32_t y, int32_t z) {
        for (int layer = 0; layer < 2; ++layer) {
            const BlockState *state = level.peekBlockPtr(x, y, z, layer);
            if (state != nullptr && LiquidView(*state).isWater())
                return true;
        }
        return false;
    }
}

bool KnockbackRules::select(ServerNetworkHandler &owner, const Actor &attacker, const Actor &target,
                            KnockbackPreset &preset) {
    const json::Value *rules = rulesOf(attacker);
    const json::Value *presets = rules == nullptr ? nullptr : rules->get("presets");
    if (presets == nullptr || !presets->isArray())
        return false;

    for (const std::unique_ptr<json::Value> &entry: presets->mArray) {
        if (entry == nullptr || !entry->isObject())
            continue;

        const json::Value *filter = entry->get("filter");
        if (filter != nullptr && !EntityFilter::test(*filter, owner, attacker, &target))
            continue;

        // the first matching preset decides: one asking for a target in water falls back to the usual knockback
        const json::Value *immersed = entry->get("check_if_target_is_immersed_in_water");
        if (immersed != nullptr && immersed->boolean(false) && !isImmersedInWater(owner, target))
            return false;

        preset.mHorizontalPower = numberOr(*entry, "horizontal_power", PRESET_HORIZONTAL_POWER);
        preset.mVerticalPower = numberOr(*entry, "vertical_power", preset.mVerticalPower);
        preset.mVerticalVelocityCap = numberOr(*entry, "vertical_velocity_cap", preset.mVerticalVelocityCap);
        preset.mSlowdownScale = numberOr(*entry, "slowdown_scale", preset.mSlowdownScale);
        const json::Value *scales = entry->get("scale_with_damage");
        preset.mScalesWithDamage = scales != nullptr && scales->boolean(false);
        const json::Value *mode = entry->get("knockback_mode");
        preset.mAlongHit = mode != nullptr && mode->string() == "hit_direction";
        const json::Value *extra = entry->get("extra_knockback_approach");
        preset.mExtraMultiplies = extra != nullptr && extra->string() == "multiply_reduced";
        return true;
    }
    return false;
}

void KnockbackRules::aim(const Actor &attacker, const Actor &target, KnockbackPreset &preset, float &awayX,
                         float &awayZ) {
    const auto *player = dynamic_cast<const ServerPlayer *>(&attacker);
    const AxisAlignedBB attackerBox = ActorPushSystem::boundingBoxOf(attacker);
    const AxisAlignedBB box = player != nullptr ? ActorPushSystem::shownBoxOf(target)
                                                : ActorPushSystem::boundingBoxOf(target);
    const Vector3f feet = attacker.getPosition();
    const Vector3f position = player != nullptr && target.isPlayer()
                                      ? static_cast<const ServerPlayer &>(target).getShownPosition()
                                      : target.getPosition();
    const float eyeY = player != nullptr ? feet.y + player->getEyeHeight()
                                         : attackerBox.mMinY + (attackerBox.mMaxY - attackerBox.mMinY) * EYE_RATIO;
    const Vector3f rotation = attacker.getRotation();
    const float pitch = rotation.x * MathConstants::DEGREES_TO_RADIANS_F;
    const float yaw = rotation.z * MathConstants::DEGREES_TO_RADIANS_F;
    const float lookX = -std::sin(yaw);
    const float lookZ = std::cos(yaw);
    const float dx = position.x - feet.x;
    const float dz = position.z - feet.z;

    // more than the angle between the look and the middle of the target
    const float side = AIM_SIDE * std::atan2(dz * lookX - dx * lookZ, dx * lookX + dz * lookZ);
    const float straightX = awayX;
    awayX = straightX * std::cos(side) - awayZ * std::sin(side);
    awayZ = awayZ * std::cos(side) + straightX * std::sin(side);

    // -1 aimed at the top of the target, 1 at its bottom
    const float top = pitchSineTo(dx, box.mMaxY - eyeY, dz);
    const float bottom = pitchSineTo(dx, box.mMinY - eyeY, dz);
    const float height = bottom == top ? 0.5f : (-std::sin(pitch) - top) / (bottom - top);
    const float low = 2.0f * std::clamp(height, 0.0f, 1.0f) - 1.0f;
    const float flat = preset.mHorizontalPower * (1.0f - 0.5f * low);
    const float lift = preset.mVerticalPower * (1.0f + 0.5f * low);

    // then towards the climb from the feet of the one to the feet of the other, neither power above its own
    const float climb = AIM_CLIMB * std::atan2(position.y - feet.y, std::sqrt(dx * dx + dz * dz));
    const float turnedFlat = flat * std::cos(climb) - lift * std::sin(climb);
    const float turnedLift = flat * std::sin(climb) + lift * std::cos(climb);
    float most = 1.0f;
    if (preset.mHorizontalPower != 0.0f)
        most = std::max(most, std::fabs(turnedFlat / preset.mHorizontalPower));
    if (preset.mVerticalPower != 0.0f)
        most = std::max(most, std::fabs(turnedLift / preset.mVerticalPower));
    preset.mHorizontalPower = turnedFlat / most;
    preset.mVerticalPower = turnedLift / most;
}

bool KnockbackRules::isImmersedInWater(ServerNetworkHandler &owner, const Actor &actor) {
    Level &level = owner.getLevelFor(actor);
    // the box of the current pose: a swimming player is 0.6 high
    const ActorSize size = ScriptRaycast::actorSize(actor);
    const Vector3f position = actor.getPosition();
    const int32_t x = (int32_t) std::floor(position.x);
    const int32_t z = (int32_t) std::floor(position.z);
    return isWaterAt(level, x, (int32_t) std::floor(position.y + size.mHeight), z)
           && isWaterAt(level, x, (int32_t) std::floor(position.y), z);
}
