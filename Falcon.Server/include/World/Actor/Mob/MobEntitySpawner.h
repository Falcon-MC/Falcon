#pragma once

#include "World/Actor/Definition/EntityDefinitions.h"
#include "Core/NBT/Tag.h"

#include <cstdint>
#include <memory>
#include <vector>

class MobActor;
class ServerNetworkHandler;

class MobEntitySpawner {
public:
    void tick(ServerNetworkHandler &owner, MobActor &mob);

    void saveNbt(Tag &data) const;

    void loadNbt(const Tag &data);

    bool hasSavedTicks() const {
        return !mSavedTicks.empty();
    }

private:
    void _start(const EntityDefinitions::Component *component);

    static void _spawn(ServerNetworkHandler &owner, MobActor &mob, const EntityDefinitions::SpawnEntity::Entry &entry);

    const EntityDefinitions::Component *mComponent = nullptr;
    std::vector<int32_t> mTicks;
    std::vector<int32_t> mSavedTicks;
    int64_t mLastTick = -1;
};

struct MobEntitySpawnerComponent {
    // spawn callbacks can transfer the mob before the next timer is drawn
    std::shared_ptr<MobEntitySpawner> mState;
};
