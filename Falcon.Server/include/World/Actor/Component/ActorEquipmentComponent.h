#pragma once

#include "World/Actor/Mob/MobEquipment.h"

struct ActorEquipmentComponent {
    static constexpr bool in_place_delete = true;

    // the hand and armor slots; the mob's chest inventory too, until it moves to the game's container component
    MobEquipment mEquipment;
};
