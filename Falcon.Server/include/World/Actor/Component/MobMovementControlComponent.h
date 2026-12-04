#pragma once

#include "World/Actor/AI/Control/JumpControl.h"
#include "World/Actor/AI/Control/LookControl.h"
#include "World/Actor/AI/Control/MoveControl.h"
#include "World/Actor/AI/Navigation/PathNavigation.h"
#include "World/Actor/Movement/RideControlState.h"

#include <memory>

struct MobMovementControls {
    PathNavigation mNavigation;
    MoveControl mMove;
    LookControl mLook;
    JumpControl mJump;
    RideControlState mRideControl;
};

struct MobMovementControlComponent {
    // goal callbacks can keep control references across a level transfer
    std::shared_ptr<MobMovementControls> mControls;
};
