#pragma once

#include "World/Actor/AI/Control/JumpControl.h"

struct JumpControlComponent {
    static constexpr bool in_place_delete = true;

    JumpControl mJumpControl;
};
