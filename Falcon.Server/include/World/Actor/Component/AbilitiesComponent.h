#pragma once

#include "World/Actor/Movement/MovementConstants.h"

#include <optional>

// the abilities a player's game mode does not settle alone; LoginHandler::buildAbilities works out the others
struct AbilitiesComponent {
    static constexpr bool in_place_delete = true;

    bool mFlying = false;
    // set by a plugin; empty: the game mode decides
    std::optional<bool> mMayFly;
    float mFlySpeed = MovementPhysics::FLY_SPEED;
};
