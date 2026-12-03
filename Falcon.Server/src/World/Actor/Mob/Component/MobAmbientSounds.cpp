#include "World/Actor/Mob/Component/MobAmbientSounds.h"

#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/EntityDataMap.h"
#include "World/Actor/Definition/Molang.h"
#include "World/Actor/Mob/MobActor.h"

#include <algorithm>
#include <cmath>

namespace {
    using ComponentId = EntityDefinitions::ComponentId;
    constexpr float TICKS_PER_SECOND = 20.0f;
    constexpr double CONDITION_EPSILON = 1.1920929e-07;

    int32_t heartbeatTicks(const EntityDefinitions::Heartbeat &heartbeat, const MobActor &mob) {
        const double seconds = Molang::evaluate(heartbeat.mIntervalExpression, mob).mNumber;
        return std::max(0, (int32_t) std::round((float) seconds * TICKS_PER_SECOND));
    }

    const std::string &ambientEvent(const EntityDefinitions::AmbientSoundInterval &ambient, const MobActor &mob) {
        for (const auto &entry: ambient.mEvents) {
            if (Molang::evaluate(entry.mCondition, mob).mNumber > CONDITION_EPSILON)
                return entry.mName;
        }
        return ambient.mName;
    }

    EntityDataEntry floatEntry(int32_t id, float value) {
        EntityDataEntry entry;
        entry.mId = id;
        entry.mFormat = EntityDataFormat::Float;
        entry.mFloatValue = value;
        return entry;
    }

    EntityDataEntry intEntry(int32_t id, int32_t value) {
        EntityDataEntry entry;
        entry.mId = id;
        entry.mFormat = EntityDataFormat::Int;
        entry.mIntValue = value;
        return entry;
    }

    EntityDataEntry stringEntry(int32_t id, const std::string &value) {
        EntityDataEntry entry;
        entry.mId = id;
        entry.mFormat = EntityDataFormat::String;
        entry.mStringValue = value;
        return entry;
    }

    void send(ServerNetworkHandler &owner, MobActor &mob, const EntityDataEntry &entry) {
        EntityDataMap metadata;
        metadata.mEntries.push_back(entry);
        owner.sendActorMetadata(mob, metadata);
    }
}

int32_t MobAmbientSounds::heartbeatTicksOf(const MobActor &mob) {
    const auto *heartbeat = mob._fields<EntityDefinitions::Heartbeat>(ComponentId::Heartbeat);
    return heartbeat == nullptr ? 0 : heartbeatTicks(*heartbeat, mob);
}

std::string MobAmbientSounds::ambientEventOf(const MobActor &mob) {
    const auto *ambient = mob._fields<EntityDefinitions::AmbientSoundInterval>(ComponentId::AmbientSoundInterval);
    return ambient == nullptr ? std::string() : ambientEvent(*ambient, mob);
}

void MobAmbientSounds::tick(ServerNetworkHandler &owner, MobActor &mob) {
    if (!mStarted) {
        // the spawn metadata carries the first values
        mStarted = true;
        mHeartbeatTicks = heartbeatTicksOf(mob);
        mAmbientEvent = ambientEventOf(mob);
    }

    if (const auto *heartbeat = mob._fields<EntityDefinitions::Heartbeat>(ComponentId::Heartbeat)) {
        const int32_t ticks = heartbeatTicks(*heartbeat, mob);
        if (ticks != mHeartbeatTicks) {
            mHeartbeatTicks = ticks;
            send(owner, mob, intEntry(HEARTBEAT_INTERVAL_DATA_ID, ticks));
        }
    }

    const auto *ambient = mob._fields<EntityDefinitions::AmbientSoundInterval>(ComponentId::AmbientSoundInterval);
    if (ambient == nullptr)
        return;
    // the event name is picked again once per interval
    if (++mAmbientTicks <= ambient->mIntervalTicks)
        return;
    mAmbientTicks = 0;
    const std::string &event = ambientEvent(*ambient, mob);
    if (event == mAmbientEvent)
        return;
    mAmbientEvent = event;
    send(owner, mob, stringEntry(AMBIENT_EVENT_DATA_ID, event));
}

void MobAmbientSounds::fillSpawnMetadata(const MobActor &mob, EntityDataMap &metadata) const {
    if (const auto *heartbeat = mob._fields<EntityDefinitions::Heartbeat>(ComponentId::Heartbeat))
        metadata.mEntries.push_back(
                intEntry(HEARTBEAT_INTERVAL_DATA_ID, mStarted ? mHeartbeatTicks : heartbeatTicks(*heartbeat, mob)));

    const auto *ambient = mob._fields<EntityDefinitions::AmbientSoundInterval>(ComponentId::AmbientSoundInterval);
    if (ambient == nullptr)
        return;
    metadata.mEntries.push_back(floatEntry(AMBIENT_INTERVAL_DATA_ID, ambient->mSeconds));
    metadata.mEntries.push_back(floatEntry(AMBIENT_RANGE_DATA_ID, ambient->mRange));
    metadata.mEntries.push_back(stringEntry(AMBIENT_EVENT_DATA_ID, mStarted ? mAmbientEvent : ambientEvent(*ambient, mob)));
}
