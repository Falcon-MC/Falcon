#pragma once

#include "World/Actor/ActorSize.h"

struct AABBDimensionsComponent {
    static constexpr bool in_place_delete = true;

    ActorSize mSize;
};
