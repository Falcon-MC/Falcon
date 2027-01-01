#pragma once

#include "Falcon/Plugin/PluginApiGuard.h"
#include "Falcon/Plugin/PluginEvent.h"
#include "Falcon/Plugin/PluginManager.h"
#include "Protocol/Types/ItemStack.h"

#include <falcon/falcon_api.h>

#include <cmath>
#include <string>

class Actor;
class BlockState;
class CommandOrigin;
class Level;
class ServerNetworkHandler;
class ServerPlayer;

namespace PluginApiHelpers {
    // a string returned to a plugin: it stays valid until the next server tick, however many calls follow
    const char *hold(std::string value);

    // a name from a closed set (block, item and entity types): valid until the server stops
    const char *intern(const std::string &value);

    // a block by name, with a JSON object of states or null for the default ones; false when there is none
    bool resolveBlock(const std::string &name, const char *statesJson, BlockState &out);

    inline std::string withNamespace(const std::string &identifier) {
        return identifier.find(':') == std::string::npos ? "minecraft:" + identifier : identifier;
    }

    inline bool isFinite(const FalconVec3 &value) {
        return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
    }

    // the start of a plugin tick: the strings of the last one are gone
    void releaseHeld();

    inline ServerNetworkHandler &owner() {
        return PluginManager::getInstance().getOwner();
    }

    inline LoadedPlugin *plugin(FalconPlugin *handle) {
        return PluginManager::fromHandle(handle);
    }

    inline ServerPlayer *player(FalconPlayer *handle) {
        return reinterpret_cast<ServerPlayer *>(handle);
    }

    inline FalconPlayer *toHandle(ServerPlayer *value) {
        return reinterpret_cast<FalconPlayer *>(value);
    }

    inline Actor *entity(FalconEntity *handle) {
        return reinterpret_cast<Actor *>(handle);
    }

    inline FalconEntity *toHandle(Actor *value) {
        return reinterpret_cast<FalconEntity *>(value);
    }

    inline Level *level(FalconLevel *handle) {
        return reinterpret_cast<Level *>(handle);
    }

    inline FalconLevel *toHandle(Level *value) {
        return reinterpret_cast<FalconLevel *>(value);
    }

    inline ItemStack *item(FalconItem *handle) {
        return reinterpret_cast<ItemStack *>(handle);
    }

    inline FalconItem *toHandle(ItemStack *value) {
        return reinterpret_cast<FalconItem *>(value);
    }

    inline PluginEvent *event(FalconEvent *handle) {
        return reinterpret_cast<PluginEvent *>(handle);
    }

    inline CommandOrigin *sender(FalconCommandSender *handle) {
        return reinterpret_cast<CommandOrigin *>(handle);
    }

    // a copy owned by the plugin until itemDestroy, without the network id of the slot it came from
    inline FalconItem *copyOf(const ItemStack &stack) {
        ItemStack *copy = new ItemStack(stack);
        copy->mUsingNetId = false;
        copy->mNetId = 0;
        return PluginApiGuard::adopt(copy);
    }

    inline ItemStack valueOf(FalconItem *handle) {
        if (handle == nullptr)
            return ItemStack::air();
        ItemStack copy = *item(handle);
        copy.mUsingNetId = false;
        copy.mNetId = 0;
        if (copy.isAir() || copy.mCount <= 0)
            return ItemStack::air();
        return copy;
    }
}
