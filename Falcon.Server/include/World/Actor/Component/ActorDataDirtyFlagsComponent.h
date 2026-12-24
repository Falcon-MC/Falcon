#pragma once

#include <bitset>
#include <cstddef>

// the actor data items changed since the last send, by id: they go out together at the end of the tick
struct ActorDataDirtyFlagsComponent {
    static constexpr bool in_place_delete = true;
    static constexpr size_t ITEM_COUNT = 192;

    std::bitset<ITEM_COUNT> mDirty;
};
