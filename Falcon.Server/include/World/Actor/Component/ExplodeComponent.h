#pragma once

#include "World/Actor/Mob/Component/MobExplode.h"

// present while minecraft:explode is active
struct ExplodeComponent {
    static constexpr bool in_place_delete = true;

    MobExplode mExplode;
};
