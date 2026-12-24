#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>

struct ActorItemCooldownsComponent {
    static constexpr bool in_place_delete = true;

    // by namespaced category, the tick it ends on
    std::unordered_map<std::string, int64_t> mEndTicks;
};
