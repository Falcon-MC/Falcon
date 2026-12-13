#pragma once

#include <cstdint>
#include <optional>

struct MobEffectComponent {
    std::optional<int64_t> mNextTick;
};
