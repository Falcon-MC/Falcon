#pragma once

#include "Protocol/Types/CameraTypes.h"

// how a player's keys move it under its camera
struct ControlSchemeComponent {
    ControlScheme mScheme = ControlScheme::LockedPlayerRelativeStrafe;
};
