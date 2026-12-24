#pragma once

#include "Core/Math/Vector3i.h"

#include <string_view>

class ItemStack;
class Level;
class MobActor;
class ServerNetworkHandler;

// the buckets that hold a water animal: the item keeps the mob's save data
class MobBucket {
public:
    static constexpr const char *FILL_SOUND = "bucket.fill.fish";

    static constexpr const char *EMPTY_SOUND = "bucket.empty.fish";

    // the bucket item that catches the mob, nullptr for the others
    static const char *itemFor(std::string_view mobType);

    static bool holdsMob(const ItemStack &item);

    // an air stack for a mob no bucket catches
    static ItemStack fill(ServerNetworkHandler &owner, const MobActor &mob);

    static void release(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const ItemStack &bucket);
};
