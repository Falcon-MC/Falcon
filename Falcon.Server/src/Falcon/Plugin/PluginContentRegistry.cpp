#include "Falcon/Plugin/PluginContentRegistry.h"

#include "World/Actor/ActorClassRegistry.h"
#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Item/ItemClassRegistry.h"
#include "Falcon/Plugin/PluginActor.h"

PluginContentRegistry &PluginContentRegistry::getInstance() {
    static PluginContentRegistry instance;
    return instance;
}

void PluginContentRegistry::addItem(const Item &base, const ItemEntry &entry) {
    mItems[base.getIdentifier()] = entry;
    addItemType(base);
}

void PluginContentRegistry::addItemType(const Item &base) {
    mItemTypes[base.getIdentifier()] = ItemClassRegistry::create(base);
}

void PluginContentRegistry::removePackItemType(const std::string &identifier) {
    if (!mItems.contains(identifier))
        mItemTypes.erase(identifier);
}

void PluginContentRegistry::addBlock(const Block &base, const BlockEntry &entry) {
    const std::string &identifier = base.getIdentifier();
    mBlocks[identifier] = entry;
    mBlockTypes[identifier] = BlockClassRegistry::create(base);
    VanillaBlocks::invalidateResolvedBlocks();
}

void PluginContentRegistry::addEntity(const std::string &identifier, const EntityEntry &entry) {
    mEntities[identifier] = entry;
    const ActorClassRegistry::Registration registration(
            identifier.c_str(),
            [](uint64_t runtimeId, const std::string &actorIdentifier) -> std::unique_ptr<ServerActor> {
                return std::make_unique<PluginActor>(runtimeId, actorIdentifier);
            });
    (void) registration;
}

void PluginContentRegistry::removePlugin(const LoadedPlugin &plugin) {
    for (auto &[identifier, entry]: mItems) {
        if (entry.mPlugin == &plugin)
            entry = ItemEntry{};
    }
    for (auto &[identifier, entry]: mBlocks) {
        if (entry.mPlugin == &plugin) {
            entry.mPlugin = nullptr;
            entry.mOnInteract = nullptr;
            entry.mOnBreak = nullptr;
            entry.mUserData = nullptr;
        }
    }
    for (auto &[identifier, entry]: mEntities) {
        if (entry.mPlugin == &plugin) {
            entry.mPlugin = nullptr;
            entry.mOnTick = nullptr;
            entry.mOnInteract = nullptr;
            entry.mUserData = nullptr;
        }
    }
}

const PluginContentRegistry::ItemEntry *PluginContentRegistry::findItem(const std::string &identifier) const {
    const auto it = mItems.find(identifier);
    return it == mItems.end() ? nullptr : &it->second;
}

const PluginContentRegistry::BlockEntry *PluginContentRegistry::findBlock(const std::string &identifier) const {
    const auto it = mBlocks.find(identifier);
    return it == mBlocks.end() ? nullptr : &it->second;
}

const PluginContentRegistry::EntityEntry *PluginContentRegistry::findEntity(const std::string &identifier) const {
    const auto it = mEntities.find(identifier);
    return it == mEntities.end() ? nullptr : &it->second;
}

const Item *PluginContentRegistry::getItemType(const std::string &identifier) const {
    const auto it = mItemTypes.find(identifier);
    return it == mItemTypes.end() ? nullptr : it->second.get();
}

const Block *PluginContentRegistry::getBlockType(const std::string &identifier) const {
    const auto it = mBlockTypes.find(identifier);
    return it == mBlockTypes.end() ? nullptr : it->second.get();
}
