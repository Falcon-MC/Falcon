#pragma once

#include "Core/Math/Vector3f.h"
#include "Core/Math/Vector3i.h"
#include "Core/NBT/Tag.h"

#include <cstdint>
#include <unordered_set>
#include <vector>

class Actor;
class ServerNetworkHandler;
class ServerPlayer;
class ItemActor;
class ItemStack;
class Level;

class ItemActorHandler {
public:
    static const int DROP_PICKUP_DELAY = 10;
    static const int DEATH_DROP_PICKUP_DELAY = 40;

    // the items dropped while it lives are shown at its end, column by column
    class DropBatch {
    public:
        explicit DropBatch(ServerNetworkHandler &owner);
        ~DropBatch();

        DropBatch(const DropBatch &) = delete;
        DropBatch &operator=(const DropBatch &) = delete;

    private:
        friend class ItemActorHandler;
        ServerNetworkHandler &mOwner;
        DropBatch *mOuter;
        std::unordered_set<uint64_t> mHeld;
    };

    static Vector3f randomDropMotion();

    static Vector3f randomDropAroundMotion();

    static Vector3f randomPopPosition(const Vector3i &block);

    static ItemActor *dropItem(ServerNetworkHandler &owner, Level &level, Vector3f position,
                               const ItemStack &item, Vector3f motion, int pickupDelay);

    static void collect(ServerNetworkHandler &owner, ItemActor &item, const Actor &collector);

    static void refresh(ServerNetworkHandler &owner, const ItemActor &item);

    /** Moves an item, saving it away when nothing loads its new column for actors. The item may be destroyed. */
    static void teleport(ServerNetworkHandler &owner, Level &level, ItemActor &item, const Vector3f &position);

    static void sendItemActorsTo(ServerNetworkHandler &owner, ServerPlayer &player);

    /** Rebuilds the lookup the two calls below read; it holds until an item is added or erased. */
    static void indexForViewers(ServerNetworkHandler &owner);

    static bool viewerNeedsRefresh(ServerNetworkHandler &owner, ServerPlayer &player);

    static void updateChangedItemsForViewer(ServerNetworkHandler &owner, ServerPlayer &player);

    static void hideIfOutOfView(ServerNetworkHandler &owner, ServerPlayer &player, uint64_t runtimeId);

    static void showColumnTo(ServerNetworkHandler &owner, ServerPlayer &player, int32_t chunkX, int32_t chunkZ);

    static void tickItemActors(ServerNetworkHandler &owner);

    static ItemActor *restoreItem(ServerNetworkHandler &owner, Level &level, const Tag &data,
                                  std::unordered_set<int64_t> *loadedIds = nullptr);

    static void saveItemsInChunk(ServerNetworkHandler &owner, Level &level, int32_t chunkX, int32_t chunkZ,
                                 std::vector<Tag> &out);
    static void unloadItemsInChunk(ServerNetworkHandler &owner, Level &level, int32_t chunkX, int32_t chunkZ);

private:
    static void removeItems(ServerNetworkHandler &owner, const std::vector<ItemActor *> &items, bool eraseStorage);
};
