#include "World/Actor/Movement/PushableByEntity.h"

#include "World/Actor/Definition/EntityFilter.h"
#include "World/Actor/Mob/MobActor.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace {
    const float MIN_DIRECTION_LENGTH = 0.0001f;
    const float TICKS_PER_SECOND = 20.0f;

    float numberIn(const json::Value &preset, const char *key, float fallback) {
        const json::Value *value = preset.get(key);
        return value == nullptr ? fallback : (float) value->number(fallback);
    }

    bool flagIn(const json::Value &preset, const char *key, bool fallback) {
        const json::Value *value = preset.get(key);
        return value == nullptr ? fallback : value->boolean(fallback);
    }
}

PushableByEntityPreset PushableByEntityPreset::read(const json::Value &preset) {
    PushableByEntityPreset result;
    const json::Value *mode = preset.get("push_mode");
    if (mode != nullptr && mode->isString() && mode->mString == "ball")
        result.mMode = PushMode::Ball;
    else if (mode != nullptr && mode->isString() && mode->mString == "none")
        result.mMode = PushMode::None;
    else if (mode != nullptr && mode->isString() && mode->mString == "legacy_boat")
        result.mMode = PushMode::LegacyBoat;
    else if (mode != nullptr && mode->isString() && mode->mString == "legacy_minecart")
        result.mMode = PushMode::LegacyMinecart;
    result.mMinDistance = numberIn(preset, "min_distance", result.mMinDistance);
    // the game's own boat and minecart presets reach without limit
    const bool legacy = result.mMode == PushMode::LegacyBoat || result.mMode == PushMode::LegacyMinecart;
    result.mMaxDistance = numberIn(preset, "max_distance",
                                   legacy ? std::numeric_limits<float>::max() : result.mMaxDistance);
    result.mStrengthMultiplier = numberIn(preset, "strength_multiplier", result.mStrengthMultiplier);
    result.mPushScaleOther = numberIn(preset, "push_scale_other", result.mPushScaleOther);
    result.mRequireCollisionOverlap = flagIn(preset, "require_collision_overlap", result.mRequireCollisionOverlap);
    result.mPushScaleSelf = numberIn(preset, "push_scale_self", result.mPushScaleSelf);
    result.mKickSpeedScale = numberIn(preset, "kick_speed_scale", result.mKickSpeedScale);
    result.mMinKickSpeed = numberIn(preset, "min_kick_speed", result.mMinKickSpeed);
    result.mMaxKickSpeed = numberIn(preset, "max_kick_speed", result.mMaxKickSpeed);
    result.mVerticalKickMultiplier = numberIn(preset, "vertical_kick_multiplier", result.mVerticalKickMultiplier);
    result.mPlaySound = flagIn(preset, "play_sound", result.mPlaySound);
    result.mSoundImpulseThreshold = numberIn(preset, "play_sound_impulse_threshold", result.mSoundImpulseThreshold);
    result.mSoundCooldownTicks = (int32_t) (numberIn(preset, "play_sound_cooldown_in_seconds", 0.0f)
                                            * TICKS_PER_SECOND);
    result.mFilters = EntityFilter::compile(preset.get("filters"));
    return result;
}

void PushableByEntityPresets::refresh(const json::Value *component) {
    if (component == mComponent)
        return;

    mComponent = component;
    mPresets.clear();
    mReach = 0.0f;
    mUsesOrdinaryFallback = component != nullptr && component->isObject() && component->mKeys.empty();
    const json::Value *presets = component == nullptr ? nullptr : component->get("presets");
    if (presets == nullptr || !presets->isArray())
        return;

    for (const std::unique_ptr<json::Value> &preset: presets->mArray) {
        mPresets.push_back(PushableByEntityPreset::read(*preset));
        const PushableByEntityPreset &added = mPresets.back();
        if (added.mMode == PushMode::Ball && !added.mRequireCollisionOverlap)
            mReach = std::max(mReach, added.mMaxDistance);
    }
}

const PushableByEntityPreset *PushableByEntity::findPreset(ServerNetworkHandler &owner, const ServerActor &self,
                                                           const PushableByEntityPresets &presets,
                                                           const Actor &pusher) {
    for (const PushableByEntityPreset &preset: presets.mPresets) {
        if (preset.mFilters == nullptr || EntityFilter::test(*preset.mFilters, owner, self, &pusher))
            return &preset;
    }
    return nullptr;
}

bool PushableByEntity::inReach(const PushableByEntityPreset &preset, float offsetX, float offsetZ, float pusherWidth) {
    const float distance = std::sqrt(offsetX * offsetX + offsetZ * offsetZ);
    return preset.mMinDistance <= distance && distance - pusherWidth * 0.5f <= preset.mMaxDistance;
}

Vector3f PushableByEntity::kick(const PushableByEntityPreset &preset, float offsetX, float offsetZ, float pusherSpeed,
                                bool selfOnGround) {
    float speed = pusherSpeed * preset.mKickSpeedScale;
    speed = speed > preset.mMaxKickSpeed ? preset.mMaxKickSpeed : std::max(speed, preset.mMinKickSpeed);

    const float length = std::sqrt(offsetX * offsetX + offsetZ * offsetZ);
    const float directionX = length < MIN_DIRECTION_LENGTH ? 0.0f : offsetX / length;
    const float directionZ = length < MIN_DIRECTION_LENGTH ? 0.0f : offsetZ / length;
    // only a grounded actor is lifted
    const float vertical = selfOnGround ? preset.mVerticalKickMultiplier : 0.0f;
    return Vector3f(preset.mPushScaleSelf * (-directionX * speed), preset.mPushScaleSelf * (vertical * speed),
                    preset.mPushScaleSelf * (speed * -directionZ));
}

std::optional<Vector3f> PushableByEntity::defaultImpulse(float offsetX, float offsetZ, float pushThrough) {
    constexpr float MIN_DISTANCE = 0.1f;
    constexpr float DEFAULT_STRENGTH = 0.05f;
    if (!std::isfinite(offsetX) || !std::isfinite(offsetZ) || !std::isfinite(pushThrough))
        return std::nullopt;

    const float distance = std::max(std::fabs(offsetX), std::fabs(offsetZ));
    if (distance < MIN_DISTANCE)
        return std::nullopt;

    const float inverse = 1.0f / std::sqrt(distance);
    const float strength = std::min(1.0f, inverse) * DEFAULT_STRENGTH;
    const float resistance = 1.0f - pushThrough;
    return Vector3f(((offsetX * inverse) * strength) * resistance, 0.0f,
                    ((offsetZ * inverse) * strength) * resistance);
}

Vector3f PushableByEntity::legacyBoatPush(const PushableByEntityPreset &preset, float offsetX, float offsetZ) {
    const float length = std::sqrt(offsetX * offsetX + offsetZ * offsetZ);
    if (!(length > 0.0f))
        return Vector3f(0.0f, 0.0f, 0.0f);

    const float inverse = 1.0f / length;
    const float strength = std::min(1.0f, inverse) * preset.mStrengthMultiplier;
    return Vector3f(-offsetX * inverse * strength * preset.mPushScaleSelf, 0.0f,
                    -offsetZ * inverse * strength * preset.mPushScaleSelf);
}
