#pragma once

#include "Core/Math/Vector3f.h"
#include "Core/Math/Vector3i.h"

#include <cstdint>
#include <string>
#include <vector>

class ServerNetworkHandler;
class ServerPlayer;
class Actor;
class ItemStack;
class ItemUseTransaction;
class Level;
class Packet;
class BlockState;
struct BlockData;
class BlockActor;
class PacketCodecContext;
class PlayerAuthInputPacket;

class BlockActionHandler {
public:
    class ViewerBatch {
    public:
        // holdsUpdates: the block updates of a column go out together, at the end or before what follows them there
        explicit ViewerBatch(ServerNetworkHandler &owner, bool holdsUpdates = false);
        ~ViewerBatch();

        ViewerBatch(const ViewerBatch &) = delete;
        ViewerBatch &operator=(const ViewerBatch &) = delete;
    };

    static void invalidateViewerBatch();

    // why a server-authoritative break was refused, for diagnostics plugins
    struct BreakRejection {
        const char *mReason = "";
        std::string mBlock;
        bool mBreaking = false;
        Vector3i mBreakingPosition;
        int64_t mElapsedTicks = 0;
        int64_t mExpectedTicks = 0;
        double mProgress = 0.0;
        double mSpeed = 0.0;
    };
    using BreakRejectionHook = void (*)(ServerPlayer &player, const Vector3i &position,
                                        const BreakRejection &rejection);

    static void setBreakRejectionHook(BreakRejectionHook hook);

    static void broadcastToViewers(ServerNetworkHandler &owner, Level &level, const Vector3f &position,
                                   const Packet &packet, const ServerPlayer *except = nullptr);

    static void broadcastBlockUpdate(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                     const BlockState &state, uint32_t layer = 0);

    // kelp, seagrass, a living sea pickle and a living coral fan a command or a script puts on dry ground come with a
    // source of water, which then flows
    static void fillWaterPlant(ServerNetworkHandler &owner, Level &level, const Vector3i &position);

    // a block a command or a script writes over a source of water keeps the water around it when it can hold some
    static void keepReplacedWater(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                  const BlockState &replaced);

    static void broadcastBlockActorData(ServerNetworkHandler &owner, Level &level, const BlockActor &blockActor);

    // shows a block to this player alone, whose movement collides with it from now on; false outside the world, in a
    // chunk the client doesn't have or when a plugin holds the packet back
    static bool sendBlockTo(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                            const BlockState &state, uint32_t layer = 0);

    // shows this player the world's block again, both layers
    static bool resetBlockFor(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position);

    // a block changing there may decide where the player's next inputs take it
    static bool isNearPlayer(const ServerPlayer &player, const Vector3f &position);

    static int32_t breakSpeedEventData(double speed);

    static void breakBlock(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position);

    // entitySource: who broke it, blockSource: the piston that did, for the custom block onBreak hook;
    // remains: what takes the place of the block, air when null; withEffects: the particles and the sound of a broken
    // block, which an explosion leaves out
    static void destroyBlock(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                             const BlockState &brokenState, bool dropItems, const ItemStack &tool,
                             const Actor *entitySource = nullptr, const Vector3i *blockSource = nullptr,
                             const BlockState *remains = nullptr, bool withEffects = true);

    // only after checking all affected blocks or for explicit command, plugin and script edits
    static void destroyBlockByServer(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                     const BlockState &brokenState, bool dropItems, const ItemStack &tool,
                                     const Actor *entitySource = nullptr, const Vector3i *blockSource = nullptr,
                                     const BlockState *remains = nullptr, bool withEffects = true);

    static void spawnBlockDrops(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                const BlockState &brokenState, const ItemStack &tool);

    // the stacks the block drops when broken with tool; level null: nothing read from a block actor
    static std::vector<ItemStack> blockDrops(ServerNetworkHandler &owner, Level *level, const Vector3i &position,
                                             const BlockState &brokenState, const ItemStack &tool);

    // the tool is right for the block, or the block needs none
    static bool canHarvest(const BlockData &block, const ItemStack &tool, const BlockState &state);

    static void startBreakingBlock(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                                   int32_t face);

    static void continueBreakingBlock(ServerNetworkHandler &owner, ServerPlayer &player);

    // cancelled: the break ended before the block broke
    static void stopBreakingBlock(ServerNetworkHandler &owner, ServerPlayer &player, bool cancelled = true);

    static void completeBreakingBlock(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position);

    // resends blocks an unprocessed input predicted to break or place: the client drops its prediction
    static void resyncDroppedInput(ServerNetworkHandler &owner, ServerPlayer &player,
                                   const PlayerAuthInputPacket &packet);

    static void sendBreakingFx(ServerNetworkHandler &owner, ServerPlayer &player);

    static bool canInteractWithBlock(ServerPlayer &player, const Vector3i &position);

    static bool canBreakBlock(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position);

    // true when the click interacted or placed
    static bool placeBlock(ServerNetworkHandler &owner, ServerPlayer &player, const ItemUseTransaction &transaction,
                           bool blockOnly = false);

    // spawn protection and the allow and deny blocks let the player change this block
    static bool mayChangeBlock(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position);

    // a solid block meets a player or an actor other than the placer
    static bool isBlockedByActor(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                 const BlockState &state, const Actor &placer);

private:
    static bool _canInteractWithBlock(ServerPlayer &player, const Vector3i &position, float rangeScalar);

    static constexpr float MAX_SYNC_DISTANCE_SQUARED = 10000.0f;

    static bool interactBlock(ServerNetworkHandler &owner, ServerPlayer &player, const ItemUseTransaction &transaction,
                              bool selectedSlotChanged, bool blockOnly);

    // compares as the client sees them: an item it only knows under another one still matches
    static bool matchesTransactionItem(const PacketCodecContext &context, const ItemStack &held, const ItemStack &sent);

    static bool isBlockChangeAllowed(Level &level, const Vector3i &position, const ServerPlayer &player);
};
