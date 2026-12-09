#pragma once

#include "World/Actor/ActorFlags.h"

struct ActorDataFlagComponent {
    static constexpr bool in_place_delete = true;

    ActorFlags mFlags;
};
