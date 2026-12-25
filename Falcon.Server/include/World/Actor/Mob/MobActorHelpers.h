#pragma once

#include "Core/Json/Json.h"
#include "World/Actor/Definition/EntityDefinitions.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>

// what the sources of MobActor share
namespace MobActorHelpers {
    inline constexpr int32_t TICKS_PER_SECOND = 20;
    inline constexpr const char *NAMEABLE_COMPONENT = "minecraft:nameable";
    inline constexpr const char *COLOR_COMPONENT = "minecraft:color";
    using ComponentId = EntityDefinitions::ComponentId;

    inline std::mt19937 &lifecycleRandom() {
        static std::mt19937 generator(std::random_device{}());
        return generator;
    }

    inline float numberIn(const json::Value *component, const char *key, float fallback) {
        const json::Value *value = component == nullptr ? nullptr : component->get(key);
        return value == nullptr ? fallback : (float) value->number(fallback);
    }

    inline bool flagIn(const json::Value &component, const char *key) {
        const json::Value *value = component.get(key);
        return value != nullptr && value->boolean(false);
    }

    inline int32_t secondsToTicks(float seconds) {
        return std::max(1, (int32_t) std::lround(seconds * (float) TICKS_PER_SECOND));
    }
}
