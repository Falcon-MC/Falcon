#include "World/Level/Block/FurnaceBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockNames.h"

FALCON_REGISTER_BLOCK(FurnaceBlock, 20);

#include "World/Level/Level.h"

#include "World/Containers/Managers/Models/FurnaceContainerManagerModel.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/Actor/FurnaceBlockActor.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "Network/ServerNetworkHandler.h"

bool FurnaceBlock::matches(const BlockState &state) {
    return matches(state.mName);
}

bool FurnaceBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:furnace" || identifier == "minecraft:lit_furnace"
           || identifier == "minecraft:blast_furnace" || identifier == "minecraft:lit_blast_furnace"
           || identifier == "minecraft:smoker" || identifier == "minecraft:lit_smoker";
}

bool FurnaceBlock::seatsPet(Level &level, const Vector3i &position, const BlockState &state) const {
    (void) level;
    (void) position;
    return state.mName == BlockNames::LIT_FURNACE;
}

FurnaceKind FurnaceBlock::kind(const BlockState &state) {
    if (state.mName == "minecraft:blast_furnace" || state.mName == "minecraft:lit_blast_furnace") {
        return FurnaceKind::BlastFurnace;
    }
    if (state.mName == "minecraft:smoker" || state.mName == "minecraft:lit_smoker") {
        return FurnaceKind::Smoker;
    }
    return FurnaceKind::Furnace;
}

ContainerType FurnaceBlock::containerType(const BlockState &state) {
    switch (kind(state)) {
        case FurnaceKind::BlastFurnace:
            return ContainerType::BlastFurnace;
        case FurnaceKind::Smoker:
            return ContainerType::Smoker;
        default:
            return ContainerType::Furnace;
    }
}

bool FurnaceBlock::onInteract(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                              const BlockState &state) const {
    FurnaceContainerManagerModel model(state);
    model.open(owner, player, position);
    return true;
}

void FurnaceBlock::onPlaced(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                            const BlockState &state, const ItemStack &usedItem, int blockFace) const {
    (void) usedItem;
    (void) blockFace;

    FurnaceBlockActor &furnace = owner.getLevelFor(player).getBlockActors().getOrCreate<FurnaceBlockActor>(position);
    furnace.mKind = kind(state);
}

void FurnaceBlock::onPlacedInLevel(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                   const BlockState &state) const {
    (void) owner;

    level.getBlockActors().getOrCreate<FurnaceBlockActor>(position).mKind = kind(state);
}

void FurnaceBlock::onBroken(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                            const BlockState &state) const {
    (void) state;

    InventoryManager::onFurnaceBroken(owner, level, position);
}

// FurnaceBlock::getComparatorSignal
int FurnaceBlock::getComparatorSignal(Level &level, const Vector3i &position, const BlockState &state) const {
    (void) state;
    return containerSignal(level, position);
}

// each kind keeps its own block actor through lighting and going out: a mismatch would drop the actor, items and
// all, the moment the block swaps
const char *FurnaceBlock::getBlockActorId() const {
    switch (kind(BlockState(getIdentifier()))) {
        case FurnaceKind::BlastFurnace:
            return FurnaceBlockActor::BLAST_FURNACE_ID;
        case FurnaceKind::Smoker:
            return FurnaceBlockActor::SMOKER_ID;
        default:
            return FurnaceBlockActor::BLOCK_ACTOR_ID;
    }
}
