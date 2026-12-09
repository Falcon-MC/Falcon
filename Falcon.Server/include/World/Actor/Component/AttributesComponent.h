#pragma once

#include "World/Actor/ActorAttributes.h"

struct AttributesComponent {
    static constexpr bool in_place_delete = true;

    ActorAttributes mAttributes;
};
