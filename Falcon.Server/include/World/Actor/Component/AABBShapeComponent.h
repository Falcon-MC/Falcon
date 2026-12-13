#pragma once

#include "World/Actor/ActorSize.h"

struct AABBShapeComponent {
    static constexpr bool in_place_delete = true;

    // the box's width and height: Falcon builds the box from them and the position where it needs one
    ActorSize mSize;
};
