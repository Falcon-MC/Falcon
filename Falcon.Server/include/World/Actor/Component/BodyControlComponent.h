#pragma once

#include "World/Actor/AI/Control/BodyControl.h"

struct BodyControlComponent {
    static constexpr bool in_place_delete = true;

    BodyControl mBodyControl;
};
