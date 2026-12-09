#pragma once

#include "World/Actor/AI/Control/LookControl.h"

struct LookControlComponent {
    static constexpr bool in_place_delete = true;

    LookControl mLookControl;
};
