#pragma once

#include "World/Actor/Mob/Component/MobDweller.h"

// outlives minecraft:dweller: a mob that loses it keeps its village and its preferred profession
struct DwellerComponent {
    static constexpr bool in_place_delete = true;

    MobDweller mDweller;
};
