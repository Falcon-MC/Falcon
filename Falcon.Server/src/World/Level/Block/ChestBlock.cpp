#include "World/Level/Block/ChestBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"

FALCON_REGISTER_BLOCK(ChestBlock, 40);

#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/Actor/ChestBlockActor.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Containers/Managers/Models/ChestContainerManagerModel.h"
#include "World/Level/Level.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Core/Event/EventBus.h"

namespace {
    const char *CHEST = "minecraft:chest";
    const char *TRAPPED_CHEST = "minecraft:trapped_chest";

    const int32_t NEIGHBOUR_OFFSETS[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};

    std::string facingOf(const BlockState &state) {
        const Tag *states = state.mStates.get("minecraft:cardinal_direction");
        if (states != nullptr && states->getType() == Tag::Type::String)
            return states->asString();

        return std::string();
    }

    bool isPerpendicularToFacing(const std::string &facing, int32_t offsetX, int32_t offsetZ) {
        const bool facesEastWest = facing == "east" || facing == "west";
        const bool facesNorthSouth = facing == "north" || facing == "south";

        if (facesEastWest)
            return offsetX == 0;
        if (facesNorthSouth)
            return offsetZ == 0;

        return true;
    }

    bool pairsWith(const BlockState &chest, const BlockState &neighbour) {
        const ChestBlock *chestBlock = VanillaBlocks::getAs<ChestBlock>(chest.mName);
        const ChestBlock *neighbourBlock = VanillaBlocks::getAs<ChestBlock>(neighbour.mName);
        return chestBlock != nullptr && neighbourBlock != nullptr && chestBlock->getKind() == neighbourBlock->getKind();
    }
}

ChestBlock::ChestBlock(const Block &base) : Block(base) {}

bool ChestBlock::matches(const std::string &identifier) {
    return identifier == CHEST || identifier == TRAPPED_CHEST;
}

bool ChestBlock::seatsPet(Level &level, const Vector3i &position, const BlockState &state) const {
    (void) state;
    const ChestBlockActor *chest = level.getBlockActors().find<ChestBlockActor>(position);
    return chest == nullptr || chest->getViewerCount() == 0;
}

ChestBlockActor &ChestBlock::getOrCreate(Level &level, const Vector3i &position) {
    return level.getBlockActors().getOrCreate<ChestBlockActor>(position);
}

void ChestBlock::pair(Level &level, const Vector3i &position) {
    ChestBlockActor &placed = getOrCreate(level, position);
    if (placed.isPaired())
        return;

    const BlockState &state = level.getBlockState(position.x, position.y, position.z);
    const std::string facing = facingOf(state);
    ServerNetworkHandler *owner = level.getOwner();

    for (const auto &offset: NEIGHBOUR_OFFSETS) {
        if (!isPerpendicularToFacing(facing, offset[0], offset[1]))
            continue;

        const Vector3i neighbour(position.x + offset[0], position.y, position.z + offset[1]);
        const BlockState &neighbourState = level.getBlockState(neighbour.x, neighbour.y, neighbour.z);
        if (!pairsWith(state, neighbourState) || facingOf(neighbourState) != facing)
            continue;

        ChestBlockActor *other = level.getBlockActors().find<ChestBlockActor>(neighbour);
        if (other == nullptr || other->isPaired())
            continue;

        if (owner != nullptr && owner->getEventBus().before().mChestPair.hasSubscribers()) {
            const bool neighbourOnLeft = (facing == "north" && neighbour.x > position.x)
                                         || (facing == "south" && neighbour.x < position.x)
                                         || (facing == "east" && neighbour.z > position.z)
                                         || (facing == "west" && neighbour.z < position.z);
            const Vector3i &left = neighbourOnLeft ? neighbour : position;
            const Vector3i &right = neighbourOnLeft ? position : neighbour;
            ChestPairBeforeEvent event(level, left, right);
            owner->getEventBus().before().mChestPair.emit(event);
            const BlockState current = level.getBlockState(position.x, position.y, position.z);
            if (current.mName != state.mName || facingOf(current) != facing)
                return;
            if (event.isCancelled())
                continue;
            const BlockState neighbourNow = level.getBlockState(neighbour.x, neighbour.y, neighbour.z);
            if (!pairsWith(state, neighbourNow) || facingOf(neighbourNow) != facing)
                continue;
        }
        ChestBlockActor *left = level.getBlockActors().find<ChestBlockActor>(position);
        other = level.getBlockActors().find<ChestBlockActor>(neighbour);
        if (left != nullptr && other != nullptr && !left->isPaired() && !other->isPaired())
            left->pairWith(*other);
        return;
    }
}

// the actor first: the placing item's data goes into it; the pair follows from onPlacedInLevel
void ChestBlock::onPlaced(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                          const BlockState &state, const ItemStack &usedItem, int blockFace) const {
    (void) state;
    (void) usedItem;
    (void) blockFace;

    getOrCreate(owner.getLevelFor(player), position);
}

void ChestBlock::onPlacedInLevel(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                 const BlockState &state) const {
    (void) state;

    pair(level, position);
    ChestBlockActor *chest = level.getBlockActors().find<ChestBlockActor>(position);
    ChestBlockActor *other = chest == nullptr ? nullptr : chest->getPair();
    if (other == nullptr)
        return;

    BlockActionHandler::broadcastBlockActorData(owner, level, *chest);
    BlockActionHandler::broadcastBlockActorData(owner, level, *other);
}

void ChestBlock::onBroken(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                          const BlockState &state) const {
    (void) state;

    ChestBlockActor *chest = level.getBlockActors().find<ChestBlockActor>(position);
    if (chest == nullptr)
        return;

    owner.closeContainersAt(level, position);

    chest->unpackLoot(owner);

    const Vector3f dropPosition((float) position.x + 0.5f, (float) position.y + 0.5f, (float) position.z + 0.5f);
    ChestInventory &inventory = chest->getInventory();
    for (int slot = 0; slot < ChestInventory::SIZE; ++slot) {
        const ItemStack &item = inventory.getContainerItem(slot);
        if (!item.isAir() && item.mCount > 0)
            ItemActorHandler::dropItem(owner, level, dropPosition, item, ItemActorHandler::randomDropMotion(),
                                       ItemActorHandler::DROP_PICKUP_DELAY);
    }

    level.getBlockActors().remove(position);
}

bool ChestBlock::onInteract(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                            const BlockState &state) const {
    (void) state;

    Level &level = owner.getLevelFor(player);
    if (level.getBlockActors().find<ChestBlockActor>(position) == nullptr)
        pair(level, position);

    ChestBlockActor &chest = getOrCreate(level, position);
    chest.unpackLoot(owner);
    if (ChestBlockActor *other = chest.getPair())
        other->unpackLoot(owner);

    ChestContainerManagerModel model;
    model.open(owner, player, position);
    return true;
}

// ChestBlock::getComparatorSignal: a double chest counts both halves
int ChestBlock::getComparatorSignal(Level &level, const Vector3i &position, const BlockState &state) const {
    (void) state;
    return containerSignal(level, position);
}

const char *ChestBlock::getBlockActorId() const {
    return ChestBlockActor::BLOCK_ACTOR_ID;
}
