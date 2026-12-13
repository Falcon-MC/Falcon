#pragma once

#include "World/Actor/AI/Control/MoveControl.h"

struct MoveControlComponent {
    static constexpr bool in_place_delete = true;

    MoveControl mMoveControl;
};
