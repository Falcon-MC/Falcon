#include "Falcon/Plugin/PluginServerApi.h"

#include "Core/Debug/BedrockLog.h"
#include "Falcon/Plugin/PluginApiHelpers.h"
#include "Falcon/Plugin/PluginContainers.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/ContainerType.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/Container.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Inventory/VirtualContainer.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Actor/SignBlockActor.h"
#include "World/Level/Block/Inventory/EnderChestInventoryStore.h"
#include "World/Level/Block/Inventory/SimpleContainerInventory.h"
#include "World/Level/Level.h"

#include <memory>
#include <string>
#include <utility>

using namespace PluginApiHelpers;

namespace {
    Vector3i toVector3i(const FalconBlockPos &value) {
        return Vector3i(value.x, value.y, value.z);
    }

    Container *containerAt(FalconLevel *handle, FalconBlockPos position) {
        BlockActor *blockActor = level(handle)->getBlockActors().find(toVector3i(position));
        return blockActor == nullptr ? nullptr : blockActor->getContainer();
    }

    uint32_t levelContainerSize(FalconLevel *handle, FalconBlockPos position) {
        const Container *container = containerAt(handle, position);
        return container == nullptr ? 0 : (uint32_t) container->getContainerSize();
    }

    FalconItem *levelContainerItem(FalconLevel *handle, FalconBlockPos position, uint32_t slot) {
        const Container *container = containerAt(handle, position);
        if (container == nullptr || slot >= (uint32_t) container->getContainerSize())
            return nullptr;
        return copyOf(container->getContainerItem((int) slot));
    }

    int levelSetContainerItem(FalconLevel *handle, FalconBlockPos position, uint32_t slot, FalconItem *stack) {
        Container *container = containerAt(handle, position);
        if (container == nullptr || slot >= (uint32_t) container->getContainerSize()
            || container->isSlotDisabled((int) slot))
            return 0;

        ItemStack value = valueOf(stack);
        if (!value.isAir() && !container->canHold(value))
            return 0;

        container->setContainerItem((int) slot, std::move(value));
        return 1;
    }

    const char *sideKey(FalconSignSide side) {
        if (side == FALCON_SIGN_FRONT)
            return "FrontText";
        return side == FALCON_SIGN_BACK ? "BackText" : nullptr;
    }

    const char *levelSignText(FalconLevel *handle, FalconBlockPos position, FalconSignSide side) {
        const char *key = sideKey(side);
        SignBlockActor *sign = level(handle)->getBlockActors().find<SignBlockActor>(toVector3i(position));
        if (key == nullptr || sign == nullptr)
            return nullptr;

        const Tag saved = sign->saveNbt();
        const Tag *face = saved.get(key);
        return hold(face != nullptr && face->isCompound() ? face->getString("Text") : std::string());
    }

    // the sign's own tag is written back whole, like a player's edit
    int levelSetSignText(FalconLevel *handle, FalconBlockPos position, FalconSignSide side, const char *text) {
        const char *key = sideKey(side);
        Level &target = *level(handle);
        SignBlockActor *sign = target.getBlockActors().find<SignBlockActor>(toVector3i(position));
        if (key == nullptr || sign == nullptr || text == nullptr)
            return 0;

        Tag data = sign->saveNbt();
        Tag face = data.get(key) != nullptr ? *data.get(key) : Tag::ofCompound();
        face.putString("Text", text);
        data.put(key, face);
        sign->loadNbt(data, owner().getCodecContext());
        BlockActionHandler::broadcastBlockActorData(owner(), target, *sign);
        return 1;
    }

    // null for a player leaving: it was saved already, and a new chest would never be freed
    SimpleContainerInventory *enderChestOf(FalconPlayer *target) {
        const ServerPlayer *value = player(target);
        EnderChestInventoryStore &store = EnderChestInventoryStore::getInstance();
        if (PluginManager::getInstance().getLeavingPlayer() == value)
            return store.find(value->getUniqueId());
        return &store.get(value->getUniqueId());
    }

    uint32_t playerEnderChestSize(FalconPlayer *target) {
        const SimpleContainerInventory *chest = enderChestOf(target);
        return chest == nullptr ? 0 : (uint32_t) chest->getContainerSize();
    }

    FalconItem *playerEnderChestItem(FalconPlayer *target, uint32_t slot) {
        const SimpleContainerInventory *chest = enderChestOf(target);
        if (chest == nullptr || slot >= (uint32_t) chest->getContainerSize())
            return nullptr;
        return copyOf(chest->getContainerItem((int) slot));
    }

    int playerSetEnderChestItem(FalconPlayer *target, uint32_t slot, FalconItem *stack) {
        SimpleContainerInventory *chest = enderChestOf(target);
        if (chest == nullptr || slot >= (uint32_t) chest->getContainerSize())
            return 0;
        chest->setContainerItem((int) slot, valueOf(stack));
        return 1;
    }
}

namespace {
    uint32_t openWindow(FalconPlugin *source, FalconPlayer *target, std::shared_ptr<Container> container,
                        const FalconWindowDescriptor *descriptor) {
        // the descriptor carries the id the protocol uses, not the server's enum
        const ContainerType type = containerTypeFromId((int32_t) descriptor->containerType);
        if (type == ContainerType::None || type == ContainerType::Inventory)
            return 0;
        InventoryManager &inventories = player(target)->getInventoryManager();
        LoadedPlugin &owner = *plugin(source);
        const uint64_t playerId = player(target)->getRuntimeId();
        if (!owner.mWindowPlayers.insert(playerId).second)
            return 0;

        const FalconWindowCloseHandler onClose = descriptor->onClose;
        void *userData = descriptor->userData;
        const int opened = inventories.openPluginWindow(
                std::move(container),
                type, toVector3i(descriptor->position), descriptor->actorUniqueId,
                [&owner, playerId, target, onClose, userData](int windowId) {
                    owner.mWindowPlayers.erase(playerId);
                    if (onClose == nullptr)
                        return;
                    const PluginApiGuard::CallScope scope(&owner);
                    try {
                        onClose(target, (uint32_t) windowId, userData);
                    } catch (...) {
                        LOG_ERROR(LogAreaID::Server, "[%s] A window close handler threw an exception",
                                  owner.mDescription.mName.c_str());
                    }
                });
        if (opened == InventoryManager::CONTAINER_ID_NONE) {
            owner.mWindowPlayers.erase(playerId);
            return 0;
        }
        return (uint32_t) opened;
    }

    uint32_t playerOpenWindow(FalconPlugin *source, FalconPlayer *target, const FalconWindowDescriptor *descriptor) {
        if (source == nullptr || target == nullptr || !plugin(source)->mEnabled || descriptor == nullptr || descriptor->size == 0
            || descriptor->size > 255)
            return 0;
        return openWindow(source, target, std::make_shared<SimpleContainerInventory>((int) descriptor->size), descriptor);
    }

    FalconItem *playerWindowItem(FalconPlayer *target, uint32_t window, uint32_t slot) {
        Container *container = player(target)->getInventoryManager().getPluginWindow((int) window);
        if (container == nullptr || slot >= (uint32_t) container->getContainerSize())
            return nullptr;
        return copyOf(container->getContainerItem((int) slot));
    }

    int playerSetWindowItem(FalconPlayer *target, uint32_t window, uint32_t slot, FalconItem *stack) {
        InventoryManager &inventories = player(target)->getInventoryManager();
        Container *container = inventories.getPluginWindow((int) window);
        if (container == nullptr || slot >= (uint32_t) container->getContainerSize())
            return 0;
        container->setContainerItem((int) slot, valueOf(stack));
        inventories.refreshPluginWindow();
        return 1;
    }

    void playerCloseWindow(FalconPlayer *target, uint32_t window) {
        InventoryManager &inventories = player(target)->getInventoryManager();
        if (inventories.getPluginWindow((int) window) != nullptr)
            inventories.onCurrentWindowRemove();
    }

    FalconContainer *containerCreate(FalconPlugin *source, uint32_t size) {
        return PluginContainers::getInstance().create(*plugin(source), size);
    }

    int containerDestroy(FalconPlugin *source, FalconContainer *handle) {
        return PluginContainers::getInstance().destroy(*plugin(source), handle) ? 1 : 0;
    }

    uint32_t containerSize(FalconContainer *handle) {
        const std::shared_ptr<VirtualContainer> container = PluginContainers::getInstance().find(handle);
        return container == nullptr ? 0 : (uint32_t) container->getContainerSize();
    }

    FalconItem *containerItem(FalconContainer *handle, uint32_t slot) {
        const std::shared_ptr<VirtualContainer> container = PluginContainers::getInstance().find(handle);
        if (container == nullptr || slot >= (uint32_t) container->getContainerSize())
            return nullptr;
        return copyOf(container->getContainerItem((int) slot));
    }

    int containerSetItem(FalconContainer *handle, uint32_t slot, FalconItem *stack) {
        const std::shared_ptr<VirtualContainer> container = PluginContainers::getInstance().find(handle);
        if (container == nullptr || slot >= (uint32_t) container->getContainerSize())
            return 0;
        container->setContainerItem((int) slot, valueOf(stack));
        return 1;
    }

    int playerSupportsContainers(FalconPlayer *target) {
        return PluginContainers::supports(*player(target)) ? 1 : 0;
    }

    uint32_t playerOpenContainer(FalconPlugin *source, FalconPlayer *target, FalconContainer *handle, const char *title,
                                 FalconContainerCloseHandler onClose, void *userData) {
        return PluginContainers::getInstance().open(*plugin(source), *player(target), handle, title, onClose, userData);
    }

    uint32_t playerOpenContainerWindow(FalconPlugin *source, FalconPlayer *target, FalconContainer *handle,
                                       const FalconWindowDescriptor *descriptor) {
        std::shared_ptr<Container> container = PluginContainers::getInstance().find(*plugin(source), handle);
        if (container == nullptr || !plugin(source)->mEnabled || descriptor == nullptr)
            return 0;
        return openWindow(source, target, std::move(container), descriptor);
    }

    int playerCloseContainer(FalconPlayer *target, FalconContainer *handle) {
        const std::shared_ptr<VirtualContainer> container = PluginContainers::getInstance().find(handle);
        return container != nullptr && PluginContainers::close(*player(target), *container) ? 1 : 0;
    }
}

void PluginServerApi::fillContainers(FalconServerApi &api) {
    api.playerOpenWindow = FALCON_API_GUARD(playerOpenWindow);
    api.playerWindowItem = FALCON_API_GUARD(playerWindowItem);
    api.playerSetWindowItem = FALCON_API_GUARD(playerSetWindowItem);
    api.playerCloseWindow = FALCON_API_GUARD(playerCloseWindow);
    api.levelContainerSize = FALCON_API_GUARD(levelContainerSize);
    api.levelContainerItem = FALCON_API_GUARD(levelContainerItem);
    api.levelSetContainerItem = FALCON_API_GUARD(levelSetContainerItem);
    api.levelSignText = FALCON_API_GUARD(levelSignText);
    api.levelSetSignText = FALCON_API_GUARD(levelSetSignText);
    api.playerEnderChestSize = FALCON_API_GUARD(playerEnderChestSize);
    api.playerEnderChestItem = FALCON_API_GUARD(playerEnderChestItem);
    api.playerSetEnderChestItem = FALCON_API_GUARD(playerSetEnderChestItem);
    api.containerCreate = FALCON_API_GUARD(containerCreate);
    api.containerDestroy = FALCON_API_GUARD(containerDestroy);
    api.containerSize = FALCON_API_GUARD(containerSize);
    api.containerItem = FALCON_API_GUARD(containerItem);
    api.containerSetItem = FALCON_API_GUARD(containerSetItem);
    api.playerSupportsContainers = FALCON_API_GUARD(playerSupportsContainers);
    api.playerOpenContainer = FALCON_API_GUARD_OR(playerOpenContainer, FALCON_CONTAINER_INVALID);
    api.playerOpenContainerWindow = FALCON_API_GUARD(playerOpenContainerWindow);
    api.playerCloseContainer = FALCON_API_GUARD(playerCloseContainer);
}
