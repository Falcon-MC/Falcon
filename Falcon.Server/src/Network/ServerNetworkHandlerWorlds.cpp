#include "Network/ServerNetworkHandler.h"
#include "Network/ServerNetworkHandlerState.h"

#include "Core/Debug/BedrockLog.h"
#include "World/Level/Storage/AutoCompaction.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/LevelGen/GeneratorRegistry.h"
#include "World/Level/LevelGen/Overworld/OverworldGenerator.h"
#include "Network/Handler/BlockActionHandler.h"
#include "World/Level/Block/Systems/PistonSystem.h"

#include <algorithm>
#include <utility>
#include <vector>
#include <stdexcept>

namespace {
    const char *const DEFAULT_WORLD_HINT = ": the world of level-name opens before the plugins, this one goes in "
                                           "worlds-autoload";
}

World &ServerNetworkHandler::_openWorld(const std::string &name, int64_t seed, bool starting,
                                        const std::string &generator) {
    const bool newWorld = !WorldManager::exists(name);
    const std::string stored = WorldManager::getStoredGenerator(name);
    const std::string &terrain = stored.empty() ? generator : stored;
    // before anything is opened: vanilla terrain next to the generator's would be there for good
    if (!terrain.empty() && !GeneratorRegistry::isOverworldGenerator(terrain))
        throw std::runtime_error("world " + name + " is made by the generator " + terrain
                                 + ", and no enabled plugin registers it"
                                 + (mWorlds.hasDefault() ? "" : DEFAULT_WORLD_HINT));

    World &world = mWorlds.add(name, _getServerViewDistance(), seed);
    if (!terrain.empty() && !world.getOverworld().useGenerator(terrain)) {
        mWorlds.remove(world.getId());
        throw std::runtime_error("The generator " + terrain + " could not start for world " + name);
    }
    if (newWorld && !terrain.empty()) {
        LevelChunk first(0, 0);
        if (!world.getOverworld().getGenerator().tryGenerate(first)) {
            mWorlds.remove(world.getId());
            throw std::runtime_error("The generator " + terrain + " failed the first chunk of world " + name);
        }
    }
    const Level::PacketBroadcaster broadcaster = [this](Level &level, const Vector3f &position, const Packet &packet) {
        BlockActionHandler::broadcastToViewers(*this, level, position, packet);
    };

    world.setVanillaDimensionsEnabled(mProperties.getEnableNether(), mProperties.getEnableEnd());
    if (!world.open(WorldManager::getWorldsDirectory(), _getChunkWorkerThreadCount(), broadcaster, this)) {
        const uint32_t id = world.getId();
        mWorlds.remove(id);
        throw std::runtime_error("Could not open world: " + name);
    }
    AutoCompaction::track(world.getOverworld());
    LOG_INFO(LogAreaID::Server, "Loaded world %s", name.c_str());

    if (!mScriptGameRules.empty()) {
        Level &overworld = world.getOverworld();
        for (const std::string &rule: mScriptGameRules)
            overworld.getGameRules().copyRule(mWorlds.getDefault().getOverworld().getGameRules(), rule);
        overworld.saveGameRules();
    }

    if (mPacksRegistered)
        world.attachTickingAreas();
    if (starting)
        mStartingWorlds.emplace_back(world.getId(), newWorld);
    else
        _dispatchWorldOpen(world, newWorld);
    return world;
}

void ServerNetworkHandler::_dispatchWorldOpen(World &world, bool created) {
    if (created) {
        EventSignal<WorldOpenAfterEvent> &init = mEventBus.after().mWorldInit;
        if (init.hasSubscribers()) {
            WorldOpenAfterEvent event(world);
            init.emit(event);
        }
    }

    EventSignal<WorldOpenAfterEvent> &load = mEventBus.after().mWorldLoad;
    if (load.hasSubscribers()) {
        WorldOpenAfterEvent event(world);
        load.emit(event);
    }
}

World *ServerNetworkHandler::loadWorld(const std::string &name, bool create, int64_t seed) {
    if (World *loaded = mWorlds.find(name))
        return loaded;

    if (!WorldManager::isValidName(name))
        return nullptr;

    const std::string stored = WorldManager::findOnDisk(name);
    if (!create && stored.empty())
        return nullptr;

    try {
        return &_openWorld(stored.empty() ? name : stored, seed);
    } catch (const std::exception &exception) {
        LOG_ERROR(LogAreaID::Server, "Could not load world %s: %s", name.c_str(), exception.what());
        return nullptr;
    }
}

World *ServerNetworkHandler::createWorld(const std::string &name, int64_t seed, const std::string &generator) {
    if (!WorldManager::isValidName(name) || generator.empty() || mWorlds.find(name) != nullptr
        || !WorldManager::findOnDisk(name).empty())
        return nullptr;

    try {
        return &_openWorld(name, seed, false, generator);
    } catch (const std::exception &exception) {
        LOG_ERROR(LogAreaID::Server, "Could not create world %s: %s", name.c_str(), exception.what());
        return nullptr;
    }
}

void ServerNetworkHandler::_openDeferredWorlds() {
    for (const std::string &name: std::exchange(mDeferredWorlds, {})) {
        // a plugin may have loaded it in onEnable
        if (mWorlds.find(name) != nullptr)
            continue;
        try {
            _openWorld(name, randomSeed(), true);
        } catch (const std::exception &exception) {
            LOG_ERROR(LogAreaID::Server, "Could not load world %s: %s", name.c_str(), exception.what());
        }
    }
}

bool ServerNetworkHandler::unloadWorld(const std::string &name, std::string &error) {
    World *world = mWorlds.find(name);
    if (world == nullptr) {
        error = "falcon.commands.world.notLoaded";
        return false;
    }

    if (world == &mWorlds.getDefault()) {
        error = "falcon.commands.world.unload.default";
        return false;
    }

    for (auto &entry: mPlayers) {
        if (entry.second.getWorldId() == world->getId()) {
            error = "falcon.commands.world.unload.occupied";
            return false;
        }
    }

    EventSignal<WorldUnloadBeforeEvent> &unload = mEventBus.before().mWorldUnload;
    if (unload.hasSubscribers()) {
        WorldUnloadBeforeEvent event(*world, name);
        unload.emit(event);
        if (event.isCancelled()) {
            error = "falcon.commands.world.unload.cancelled";
            return false;
        }
    }

    // a command block or script of this very world may be ticking under this call: torn down once the tick is over
    const uint32_t id = world->getId();
    postToMainThread([this, id, name] { _unloadWorldNow(id, name); });
    return true;
}

void ServerNetworkHandler::_unloadWorldNow(uint32_t id, const std::string &name) {
    World *world = mWorlds.find(id);
    if (world == nullptr || world->getName() != name)
        return;
    const auto occupied = [&] {
        return std::any_of(mPlayers.begin(), mPlayers.end(),
                           [id](const auto &entry) { return entry.second.getWorldId() == id; });
    };
    if (occupied()) {
        LOG_WARN(LogAreaID::Server, "Kept world %s loaded: a player entered it before it unloaded", name.c_str());
        return;
    }

    const std::vector<Level *> levels = world->getLevels();
    const bool checkpoint = std::any_of(levels.begin(), levels.end(), [&](const Level *level) {
        return !_columnsNeedingCheckpoint(*level, world->getActorLoadedChunks(level->getDimensionType())).empty();
    });
    if (checkpoint) {
        saveCheckpoint({}, false);
        getSaveJournal().finishWorlds();
    } else {
        _notifyWorldSave(world);
    }
    if (mWorlds.find(id) != world)
        return;
    if (occupied()) {
        LOG_WARN(LogAreaID::Server, "Kept world %s loaded: a player entered it during its save", name.c_str());
        return;
    }

    for (Level *level: world->getLevels()) {
        PistonSystem::finishMoves(*this, *level);
        std::unordered_set<int64_t> &loadedChunks = world->getActorLoadedChunks(level->getDimensionType());
        for (auto column = loadedChunks.begin(); column != loadedChunks.end();) {
            const int32_t chunkX = (int32_t) (*column >> 32);
            const int32_t chunkZ = (int32_t) (*column & 0xffffffff);
            if (!saveActorsForChunk(*level, chunkX, chunkZ, true)) {
                LOG_WARN(LogAreaID::Server, "Kept world %s loaded after a chunk save failed", name.c_str());
                return;
            }
            column = loadedChunks.erase(column);
        }
        if (!saveStrayActors(*level, loadedChunks)) {
            LOG_WARN(LogAreaID::Server, "Kept world %s loaded after an entity save failed", name.c_str());
            return;
        }
    }

    std::vector<int64_t> stranded;
    for (auto &entry: mActors) {
        if (entry.second->getWorldId() == world->getId())
            stranded.push_back(entry.first);
    }
    // removal callbacks can create actors in a level whose registry is about to be destroyed
    for (const int64_t uniqueId: stranded)
        _unregisterActor(uniqueId, ActorRemoval::WorldClosing);

    mItemEntities.erase(std::remove_if(mItemEntities.begin(), mItemEntities.end(),
                                       [world](const std::unique_ptr<ItemActor> &item) {
                                           return item->getWorldId() == world->getId();
                                       }),
                        mItemEntities.end());

    for (auto it = mLingeringClouds.begin(); it != mLingeringClouds.end();) {
        if (it->second.mWorldId == world->getId())
            it = mLingeringClouds.erase(it);
        else
            ++it;
    }

    for (Level *level: world->getLevels()) {
        PistonSystem::forgetLevel(*level);
        mScriptEngine.forgetLevel(*level);
    }
    for (const Level *level: world->getLevels()) {
        mState->mDeferredUnloads.erase(level);
        mState->mHeldUnloads.erase(level);
    }
    world->saveAll();
    AutoCompaction::untrack(world->getOverworld());
    world->close();
    LOG_INFO(LogAreaID::Server, "Unloaded world %s", name.c_str());
    mWorlds.remove(id);
}
