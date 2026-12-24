#pragma once

#include "World/Actor/ActorPropertyValues.h"

// the entity properties of the actor's definition
struct PropertyComponent {
    static constexpr bool in_place_delete = true;

    ActorPropertyValues mValues;
};
