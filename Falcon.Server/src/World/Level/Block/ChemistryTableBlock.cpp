#include "World/Level/Block/ChemistryTableBlock.h"

#include "Network/Handler/BlockActionHandler.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Containers/Managers/Models/BlockContainerManagerModel.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Actor/ContainerBlockActor.h"
#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Level.h"
#include "Protocol/Packets/LabTablePacket.h"

FALCON_REGISTER_BLOCK(ChemistryTableBlock, 10);

bool ChemistryTableBlock::matches(const std::string &identifier) {
    return containerTypeOf(identifier) != ContainerType::None;
}

ContainerType ChemistryTableBlock::containerTypeOf(const std::string &identifier) {
    if (identifier == BlockNames::COMPOUND_CREATOR)
        return ContainerType::CompoundCreator;
    if (identifier == BlockNames::ELEMENT_CONSTRUCTOR)
        return ContainerType::ElementConstructor;
    if (identifier == BlockNames::MATERIAL_REDUCER)
        return ContainerType::MaterialReducer;
    if (identifier == BlockNames::LAB_TABLE)
        return ContainerType::LabTable;
    return ContainerType::None;
}

bool ChemistryTableBlock::onInteract(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                                     const BlockState &state) const {
    Level &level = owner.getLevelFor(player);
    if (!level.isEducationFeaturesEnabled())
        return false;

    const ContainerType type = containerTypeOf(state.mName);
    if (type != ContainerType::LabTable)
        return player.getInventoryManager().onClientOpenChemistryTable(type, position);

    level.getBlockActors().getOrCreate<ChemistryTableBlockActor>(position);
    BlockContainerManagerModel model(ContainerType::LabTable);
    return model.open(owner, player, position);
}

void ChemistryTableBlock::onBroken(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                   const BlockState &) const {
    ChemistryTableBlockActor *table = level.getBlockActors().find<ChemistryTableBlockActor>(position);
    if (table == nullptr)
        return;

    const Vector3f center((float) position.x + 0.5f, (float) position.y + 0.5f, (float) position.z + 0.5f);
    SimpleContainerInventory &inventory = table->getInventory();
    for (int slot = 0; slot < inventory.getContainerSize(); ++slot) {
        const ItemStack &item = inventory.getContainerItem(slot);
        if (!item.isAir())
            ItemActorHandler::dropItem(owner, level, center, item, ItemActorHandler::randomDropMotion(),
                                       ItemActorHandler::DROP_PICKUP_DELAY);
    }
    inventory.clear();
    level.getBlockActors().remove(position);
}

const char *ChemistryTableBlock::getBlockActorId() const {
    return getIdentifier() == BlockNames::LAB_TABLE ? ChemistryTableBlockActor::BLOCK_ACTOR_ID : nullptr;
}

void ChemistryTableBlock::react(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                const ChemistryRecipes::Reaction &reaction) {
    const Vector3f center((float) position.x + 0.5f, (float) position.y + 0.5f, (float) position.z + 0.5f);
    LabTablePacket packet;
    packet.mType = LabTableType::StartReaction;
    packet.mPosition = position;
    packet.mReactionType = reaction.mType;
    BlockActionHandler::broadcastToViewers(owner, level, center, packet);

    ItemStack product;
    product.mDefinition = owner.getItemDefinitions().getDefinition(reaction.mItem);
    if (product.mDefinition == nullptr || reaction.mCount <= 0)
        return;
    product.mDamage = reaction.mAux;
    product.mCount = reaction.mCount;
    ItemActorHandler::dropItem(owner, level, Vector3f(center.x, (float) position.y + 1.1f, center.z), product,
                               ItemActorHandler::randomDropMotion(), ItemActorHandler::DROP_PICKUP_DELAY);
}
