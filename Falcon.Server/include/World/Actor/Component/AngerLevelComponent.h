#pragma once

#include "World/Actor/Mob/Component/MobAngerLevel.h"

struct AngerLevelComponent {
    static constexpr bool in_place_delete = true;

    MobAngerLevel mAngerLevel;
};
