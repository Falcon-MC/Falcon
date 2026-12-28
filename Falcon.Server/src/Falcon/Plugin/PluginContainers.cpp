#include "Falcon/Plugin/PluginContainers.h"

#include "Core/Debug/BedrockLog.h"
#include "Falcon/Plugin/LoadedPlugin.h"
#include "Falcon/Plugin/PluginApiGuard.h"
#include "Falcon/Plugin/PluginManager.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Codec/ProtocolCodec.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Inventory/VirtualContainer.h"

#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace {
    static_assert(FALCON_CONTAINER_MAX_SIZE == VirtualContainer::MAX_SIZE);
    static_assert(FALCON_CONTAINER_MAX_TITLE_LENGTH == VirtualContainer::MAX_TITLE_LENGTH);
    static_assert(FALCON_CONTAINER_PLAYER_NOT_READY == (uint32_t) VirtualContainerOpenResult::PlayerNotReady);
    static_assert(FALCON_CONTAINER_PLAYER_DEAD == (uint32_t) VirtualContainerOpenResult::PlayerDead);
    static_assert(FALCON_CONTAINER_PLAYER_SLEEPING == (uint32_t) VirtualContainerOpenResult::PlayerSleeping);
    static_assert(FALCON_CONTAINER_PLAYER_SPECTATING == (uint32_t) VirtualContainerOpenResult::PlayerSpectating);
    static_assert(FALCON_CONTAINER_PREVIOUS_SCREEN_CLOSING
                  == (uint32_t) VirtualContainerOpenResult::PreviousScreenClosing);
    static_assert(FALCON_CONTAINER_SCREEN_OPEN == (uint32_t) VirtualContainerOpenResult::ContainerScreenOpen);
    static_assert(FALCON_CONTAINER_CLOSED_BY_PLAYER == (uint32_t) VirtualContainerCloseReason::PlayerClosed);
    static_assert(FALCON_CONTAINER_CLOSED_DEATH == (uint32_t) VirtualContainerCloseReason::PlayerDied);
    static_assert(FALCON_CONTAINER_CLOSED_LEFT == (uint32_t) VirtualContainerCloseReason::PlayerLeft);
    static_assert(FALCON_CONTAINER_CLOSED_SPECTATING == (uint32_t) VirtualContainerCloseReason::PlayerSpectating);
    static_assert(FALCON_CONTAINER_CLOSED_BY_SERVER == (uint32_t) VirtualContainerCloseReason::ServerClosed);
    static_assert(FALCON_CONTAINER_CLOSED_USER_BUSY == (uint32_t) VirtualContainerCloseReason::UserBusy);

    const VirtualContainer *keyOf(FalconContainer *handle) {
        return reinterpret_cast<const VirtualContainer *>(handle);
    }
}

PluginContainers &PluginContainers::getInstance() {
    static PluginContainers instance;
    return instance;
}

FalconContainer *PluginContainers::create(LoadedPlugin &plugin, uint32_t size) {
    if (size < (uint32_t) VirtualContainer::MIN_SIZE || size > (uint32_t) VirtualContainer::MAX_SIZE)
        return nullptr;
    // no owning script: its screens fire no script event
    auto container = std::make_shared<VirtualContainer>((int) size, std::string(), nullptr);
    VirtualContainer *key = container.get();
    mContainers.emplace(key, Entry{std::move(container), &plugin});
    return reinterpret_cast<FalconContainer *>(key);
}

std::shared_ptr<VirtualContainer> PluginContainers::find(FalconContainer *handle) const {
    const auto found = mContainers.find(keyOf(handle));
    return found == mContainers.end() ? nullptr : found->second.mContainer;
}

std::shared_ptr<VirtualContainer> PluginContainers::find(const LoadedPlugin &plugin, FalconContainer *handle) const {
    const auto found = mContainers.find(keyOf(handle));
    return found == mContainers.end() || found->second.mPlugin != &plugin ? nullptr : found->second.mContainer;
}

bool PluginContainers::destroy(LoadedPlugin &plugin, FalconContainer *handle) {
    const std::shared_ptr<VirtualContainer> container = find(plugin, handle);
    if (container == nullptr)
        return false;
    // gone first: a close handler cannot open it again
    mContainers.erase(container.get());
    _closeScreens(*container);
    return true;
}

FalconContainerOpenResult PluginContainers::open(LoadedPlugin &plugin, ServerPlayer &player, FalconContainer *handle,
                                                 const char *title, FalconContainerCloseHandler onClose,
                                                 void *userData) {
    const std::shared_ptr<VirtualContainer> container = find(plugin, handle);
    if (container == nullptr || !plugin.mEnabled
        || (title != nullptr && std::strlen(title) > VirtualContainer::MAX_TITLE_LENGTH))
        return FALCON_CONTAINER_INVALID;
    if (!supports(player))
        return FALCON_CONTAINER_UNSUPPORTED;

    const auto screen = std::make_shared<Screen>(Screen{&plugin, &player, onClose, userData});
    // before the packet goes out: whatever ends the screen finds it
    mScreens.push_back(screen);
    const VirtualContainerOpenResult result = player.getInventoryManager().openVirtualContainer(
            container,
            [this, screen](VirtualContainerCloseReason reason) {
                _finish(screen, (FalconContainerCloseReason) reason);
            },
            title == nullptr ? std::string() : std::string(title));
    if (result != VirtualContainerOpenResult::Opened)
        mScreens.remove(screen);
    return (FalconContainerOpenResult) result;
}

bool PluginContainers::supports(const ServerPlayer &player) {
    const std::shared_ptr<const ProtocolCodec> &codec = player.getCodec();
    return codec == nullptr || codec->supports(MinecraftPacketIds::VirtualContainerOpen);
}

bool PluginContainers::close(ServerPlayer &player, const VirtualContainer &container) {
    InventoryManager &inventories = player.getInventoryManager();
    if (inventories.getVirtualContainer() == &container)
        return inventories.closeVirtualContainer(VirtualContainerCloseReason::ServerClosed);
    const int window = inventories.getContainerWindowId();
    if (inventories.getPluginWindow(window) != &container)
        return false;
    inventories.onCurrentWindowRemove();
    return inventories.getPluginWindow(window) == nullptr;
}

void PluginContainers::closeScreens(LoadedPlugin &plugin) {
    std::vector<std::shared_ptr<VirtualContainer>> containers;
    for (const auto &entry: mContainers) {
        if (entry.second.mPlugin == &plugin)
            containers.push_back(entry.second.mContainer);
    }
    for (const std::shared_ptr<VirtualContainer> &container: containers)
        _closeScreens(*container);

    std::vector<std::shared_ptr<Screen>> waiting;
    for (const std::shared_ptr<Screen> &screen: mScreens) {
        if (screen->mPlugin == &plugin)
            waiting.push_back(screen);
    }
    for (const std::shared_ptr<Screen> &screen: waiting)
        _finish(screen, FALCON_CONTAINER_CLOSED_BY_SERVER);
}

void PluginContainers::removePlugin(LoadedPlugin &plugin) {
    closeScreens(plugin);
    std::erase_if(mContainers, [&plugin](const auto &entry) { return entry.second.mPlugin == &plugin; });
}

void PluginContainers::_finish(const std::shared_ptr<Screen> &screen, FalconContainerCloseReason reason) {
    mScreens.remove(screen);
    const FalconContainerCloseHandler onClose = std::exchange(screen->mOnClose, nullptr);
    if (onClose == nullptr)
        return;
    const PluginApiGuard::CallScope scope(screen->mPlugin);
    try {
        onClose(reinterpret_cast<FalconPlayer *>(screen->mPlayer), reason, screen->mUserData);
    } catch (...) {
        LOG_ERROR(LogAreaID::Server, "[%s] A container close handler threw an exception",
                  screen->mPlugin->mDescription.mName.c_str());
    }
}

void PluginContainers::_closeScreens(const VirtualContainer &container) {
    std::vector<ServerPlayer *> viewers;
    for (auto &entry: PluginManager::getInstance().getOwner().getPlayers()) {
        InventoryManager &inventories = entry.second.getInventoryManager();
        if (inventories.getVirtualContainer() == &container
            || inventories.getPluginWindow(inventories.getContainerWindowId()) == &container)
            viewers.push_back(&entry.second);
    }
    for (ServerPlayer *viewer: viewers)
        close(*viewer, container);
}
