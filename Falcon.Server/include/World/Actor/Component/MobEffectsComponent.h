#pragma once

#include "World/Actor/MobEffect.h"

#include <cstdint>
#include <unordered_map>

struct MobEffectsComponent {
    static constexpr bool in_place_delete = true;

    // by effect id
    std::unordered_map<int32_t, MobEffectInstance> mEffects;
};
