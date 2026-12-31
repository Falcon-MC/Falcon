#pragma once

#include "World/Actor/Mob/Component/MobAdmiration.h"

struct AdmireItemComponent {
    static constexpr bool in_place_delete = true;

    MobAdmiration mAdmiration;
};
