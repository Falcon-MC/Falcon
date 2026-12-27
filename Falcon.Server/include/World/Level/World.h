#pragma once

#include "World/Level/Dimension/Dimension.h"
#include "World/Level/Dimension/EndDragonFight.h"
#include "World/Level/Level.h"
#include "World/Level/PositionTrackingDB.h"
#include "World/Level/TickingAreaManager.h"
#include "World/Level/Block/Systems/StructureBlockSystem.h"

#include <unordered_map>
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

class ServerNetworkHandler;

// time, weather, game rules, seed and spawn live on the overworld Level, the only one saving level.dat;
// the Nether and the End share its database
class World {
public:
    World(uint32_t id, const std::string &name, int viewDistance, int64_t seed);

    ~World();

    World(const World &) = delete;

    World &operator=(const World &) = delete;

    bool open(const std::string &worldsDirectory, size_t workerThreads, const Level::PacketBroadcaster &broadcaster,
              ServerNetworkHandler *owner);

    // reads chunks: the blocks and items of the packs must be registered first
    void attachTickingAreas();

    void saveAll(bool wait = false);

    // Nether and End first: they write through the overworld database
    void close();

    uint32_t getId() const {
        return mId;
    }

    const std::string &getName() const {
        return mOverworld->getName();
    }

    int64_t getSeed() const {
        return mOverworld->getSeed();
    }

    Level &getOverworld() {
        return *mOverworld;
    }

    // an unknown custom dimension reads as the overworld
    Level &getLevel(DimensionType dimension);

    // opens a registered custom dimension's level: void generation, the overworld's database
    Level &addCustomLevel(DimensionType dimension);

    // false for a turned-off Nether or End (enable-nether, enable-end) and an unknown custom dimension
    bool hasLevel(DimensionType dimension) const;

    // set before open: a turned-off Nether or End is never opened, loaded, ticked or saved, and nothing travels
    // there; its level object stays so references to it stay valid
    void setVanillaDimensionsEnabled(bool nether, bool end) {
        mNetherEnabled = nether;
        mTheEndEnabled = end;
    }

    // the levels that run: a turned-off Nether or End is left out
    std::vector<Level *> getLevels();

    StructureBlockSystem &getStructureBlocks() {
        return mStructureBlocks;
    }

    TickingAreaManager &getTickingAreas() {
        return mTickingAreas;
    }

    EndDragonFight &getDragonFight() {
        return *mDragonFight;
    }

    PositionTrackingDB &getPositionTracking() {
        return mPositionTracking;
    }

    std::unordered_set<int64_t> &getActorLoadedChunks(DimensionType dimension) {
        return mActorLoadedChunks[Dimension::toId(dimension)];
    }

    struct ActiveView {
        std::vector<int64_t> mCenters;
        int mTickDistance = -1;
    };

    // a ticking area change invalidates the views even when no player changed chunks
    std::unordered_map<int32_t, ActiveView> mActiveViews;
    bool mEnoughPlayersSleeping = false;

private:
    void _saveDragonFight();

    uint32_t mId;
    // every dimension's actors, told apart by their DimensionTypeComponent; declared before the levels
    std::unique_ptr<entt::registry> mActorRegistry;
    std::unique_ptr<Level> mOverworld;
    std::unique_ptr<Level> mNether;
    std::unique_ptr<Level> mTheEnd;
    std::unordered_map<int32_t, std::unique_ptr<Level>> mCustomLevels;
    // what open gave: custom levels open later, after the startup event
    size_t mWorkerThreads = 0;
    Level::PacketBroadcaster mBroadcaster;
    ServerNetworkHandler *mOwner = nullptr;
    std::unique_ptr<EndDragonFight> mDragonFight;
    bool mNetherEnabled = true;
    bool mTheEndEnabled = true;
    // kept whole: fields the server ignores are written back unchanged
    Tag mTheEndData = Tag::ofCompound();
    TickingAreaManager mTickingAreas;
    StructureBlockSystem mStructureBlocks;
    PositionTrackingDB mPositionTracking;
    std::unordered_map<int32_t, std::unordered_set<int64_t>> mActorLoadedChunks;
};
