#include "World/Level/Block/Actor/DataDrivenBlockActor.h"

#include "Core/Debug/BedrockLog.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Level.h"

#include <utility>

namespace {
    const char *TAG_ITEMS = "Items";
    const char *TAG_SLOT_COUNT = "slot_count";
    const char *TAG_TITLE = "title";

    // the container's own fields: the game writes them for the client too
    void putContainer(Tag &data, const std::optional<SimpleContainerInventory> &container,
                      const std::optional<std::string> &title) {
        if (!container.has_value())
            return;
        data.putByte(TAG_SLOT_COUNT, (int8_t) container->getContainerSize());
        if (title.has_value())
            data.putString(TAG_TITLE, *title);
    }
}

// the common fields, the dynamic properties and the entity storage are saved with every block actor
Tag DataDrivenBlockActor::saveNbt() const {
    Tag data = Tag::ofCompound();
    putContainer(data, mContainer, mTitle);
    if (mContainer.has_value())
        data.put(TAG_ITEMS, mContainer->saveItems());
    return data;
}

Tag DataDrivenBlockActor::getSpawnCompound() const {
    Tag data = BlockActor::getSpawnCompound();
    putContainer(data, mContainer, mTitle);
    return data;
}

// sized as saved: the block's definition trims it on its first tick
void DataDrivenBlockActor::loadNbt(const Tag &data, const PacketCodecContext &context) {
    mContainer.reset();
    mTitle.reset();
    const int slots = (int) (uint8_t) data.getByte(TAG_SLOT_COUNT, 0);
    if (slots < MIN_SLOTS)
        return;
    mContainer.emplace(slots);
    if (const Tag *items = data.get(TAG_ITEMS))
        mContainer->loadItems(*items, context);
    if (data.contains(TAG_TITLE))
        mTitle = data.getString(TAG_TITLE, std::string());
}

bool DataDrivenBlockActor::tick(ServerNetworkHandler &owner) {
    (void) owner;
    if (mLevel == nullptr)
        return true;
    const BlockState *state = mLevel->peekBlockPtr(mPosition.x, mPosition.y, mPosition.z);
    if (state == nullptr)
        return true;
    const CustomBlockDefinition *custom = CustomContentRegistry::getInstance().findBlock(state->mName);
    if (custom == nullptr || !custom->mBlockEntity)
        return false;
    configure(*custom);
    return true;
}

DataDrivenBlockActor *DataDrivenBlockActor::attach(Level &level, const Vector3i &position, const BlockState &state) {
    const CustomBlockDefinition *custom = CustomContentRegistry::getInstance().findBlock(state.mName);
    if (custom == nullptr || !custom->mBlockEntity)
        return nullptr;
    DataDrivenBlockActor *actor = level.getBlockActors().find<DataDrivenBlockActor>(position);
    if (actor == nullptr)
        actor = &level.getBlockActors().getOrCreate<DataDrivenBlockActor>(position);
    actor->configure(*custom);
    if (custom->mEntityStorage)
        actor->enableEntityStorage();
    return actor;
}

void DataDrivenBlockActor::configure(const CustomBlockDefinition &block) {
    mTitle = block.mContainerTitle;
    if (block.mContainerSlots < MIN_SLOTS) {
        mContainer.reset();
        return;
    }
    if (mContainer.has_value() && mContainer->getContainerSize() == block.mContainerSlots)
        return;

    SimpleContainerInventory resized(block.mContainerSlots);
    if (mContainer.has_value()) {
        for (int slot = 0; slot < mContainer->getContainerSize(); ++slot) {
            const ItemStack &item = mContainer->getContainerItem(slot);
            if (item.isAir())
                continue;
            if (slot < block.mContainerSlots)
                resized.setContainerItem(slot, item);
            else
                LOG_WARN(LogAreaID::Server,
                         "Discarding an item saved in slot %d of a data driven block container that now only has %d "
                         "slots",
                         slot, block.mContainerSlots);
        }
    }
    mContainer = std::move(resized);
}

void DataDrivenBlockActor::dropContents(ServerNetworkHandler &owner, Level &level) {
    if (!mContainer.has_value())
        return;
    unpackLoot(owner);
    const Vector3f position((float) mPosition.x + 0.5f, (float) mPosition.y + 0.5f, (float) mPosition.z + 0.5f);
    for (int slot = 0; slot < mContainer->getContainerSize(); ++slot) {
        const ItemStack &item = mContainer->getContainerItem(slot);
        if (!item.isAir() && item.mCount > 0)
            ItemActorHandler::dropItem(owner, level, position, item, ItemActorHandler::randomDropMotion(),
                                       ItemActorHandler::DROP_PICKUP_DELAY);
    }
    mContainer->clear();
}
