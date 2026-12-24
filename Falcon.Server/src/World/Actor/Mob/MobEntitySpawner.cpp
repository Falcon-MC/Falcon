#include "World/Actor/Mob/MobEntitySpawner.h"

#include "World/Actor/Definition/EntityEvents.h"
#include "World/Actor/Definition/EntityFilter.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/RideSystem.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"

#include <algorithm>
#include <random>

namespace {
    const char *const TAG_SPAWN_TIMERS = "SpawnEntityTimers";
    const int32_t CONSUMED = -1;
    // the wait is drawn on the next pass
    const int32_t UNDRAWN = 0;

    std::mt19937 &spawnRandom() {
        static std::mt19937 generator(std::random_device{}());
        return generator;
    }

    int32_t waitTicks(const EntityDefinitions::SpawnEntity::Entry &entry) {
        const int32_t minimum = std::max(0, entry.mMinimumWait);
        if (entry.mMaximumWait <= minimum)
            return minimum;
        return std::uniform_int_distribution<int32_t>(minimum, entry.mMaximumWait - 1)(spawnRandom());
    }
}

void MobEntitySpawner::tick(ServerNetworkHandler &owner, MobActor &mob) {
    const auto *component = mob._component(EntityDefinitions::ComponentId::SpawnEntity);
    const int64_t currentTick = owner.getCurrentTick();
    if (component == mComponent && currentTick == mLastTick)
        return;

    mLastTick = currentTick;
    if (component != mComponent)
        _start(component);

    if (component == nullptr)
        return;

    const auto &entries = std::get<EntityDefinitions::SpawnEntity>(component->mFields).mEntries;
    for (size_t index = 0; index < entries.size() && index < mTicks.size(); ++index) {
        int32_t &ticks = mTicks[index];
        if (ticks == CONSUMED)
            continue;

        const auto &entry = entries[index];
        if (ticks == UNDRAWN)
            ticks = waitTicks(entry);
        if (ticks > 1) {
            --ticks;
            continue;
        }

        // spent even when the filters refuse the spawn
        ticks = entry.mSingleUse ? CONSUMED : UNDRAWN;
        if (entry.mFilter == nullptr || EntityFilter::test(*entry.mFilter, owner, mob))
            _spawn(owner, mob, entry);
    }
}

void MobEntitySpawner::_start(const EntityDefinitions::Component *component) {
    mComponent = component;
    mTicks.clear();
    if (component != nullptr) {
        mTicks.resize(std::get<EntityDefinitions::SpawnEntity>(component->mFields).mEntries.size(), UNDRAWN);
    }

    if (!mSavedTicks.empty() && mSavedTicks.size() == mTicks.size())
        mTicks = mSavedTicks;
    mSavedTicks.clear();
}

void MobEntitySpawner::_spawn(ServerNetworkHandler &owner, MobActor &mob,
                              const EntityDefinitions::SpawnEntity::Entry &entry) {
    Level &level = owner.getLevelFor(mob);
    const Vector3f position = mob.getPosition();
    mob.playDefinitionSound(owner, entry.mSound);
    if (entry.mEntity.empty()) {
        for (int32_t spawned = 0; spawned < entry.mCount; ++spawned) {
            owner.spawnItemActor(level, entry.mItem, 1, position);
            EntityEvents::fireTrigger(owner, mob, entry.mItemEvent);
        }
        return;
    }

    const auto configure = [&entry](ServerActor &actor) {
        if (auto *child = dynamic_cast<MobActor *>(&actor))
            child->setSpawnEvent(entry.mSpawnEvent);
    };
    for (int32_t spawned = 0; spawned < entry.mCount; ++spawned) {
        auto *child = dynamic_cast<MobActor *>(owner.spawnActor(level, entry.mEntity, position, configure));
        if (child == nullptr)
            continue;
        // its spawn event gives it the components asked for below
        child->startDefinition(owner);
        if (entry.mLeashed && child->getLeashableComponent() != nullptr)
            child->getLeash().attach(owner, *child, mob.getUniqueId());
        if (entry.mBorn && child->acceptsRider(mob))
            RideSystem::mount(owner, mob, *child, false);
    }
}

void MobEntitySpawner::saveNbt(Tag &data) const {
    const std::vector<int32_t> &ticks = mComponent != nullptr ? mTicks : mSavedTicks;
    if (!ticks.empty())
        data.put(TAG_SPAWN_TIMERS, Tag::ofIntArray(ticks));
}

void MobEntitySpawner::loadNbt(const Tag &data) {
    const Tag *timers = data.get(TAG_SPAWN_TIMERS);
    mSavedTicks.clear();
    if (timers != nullptr && timers->getType() == Tag::Type::IntArray)
        mSavedTicks = timers->asIntArray();

    mComponent = nullptr;
    mTicks.clear();
    mLastTick = -1;
}
