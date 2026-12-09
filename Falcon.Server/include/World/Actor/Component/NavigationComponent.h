#pragma once

#include "World/Actor/AI/Navigation/PathNavigation.h"

struct NavigationComponent {
    static constexpr bool in_place_delete = true;

    PathNavigation mNavigation;
};
