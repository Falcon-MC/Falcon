#include "World/Actor/Mob/Component/MobAmbientSounds.h"

#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/EntityDataMap.h"
#include "World/Actor/Component/AmbientSoundServerComponent.h"
#include "World/Actor/Component/HeartbeatServerComponent.h"
#include "World/Actor/Definition/Molang.h"
#include "World/Actor/Mob/MobActor.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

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

    void appendAmbient(EntityDataMap &metadata, const EntityDefinitions::AmbientSoundInterval &ambient,
                       const std::string &event) {
        metadata.mEntries.push_back(floatEntry(MobAmbientSounds::AMBIENT_INTERVAL_DATA_ID, ambient.mSeconds));
        metadata.mEntries.push_back(floatEntry(MobAmbientSounds::AMBIENT_RANGE_DATA_ID, ambient.mRange));
        metadata.mEntries.push_back(stringEntry(MobAmbientSounds::AMBIENT_EVENT_DATA_ID, event));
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
    const entt::handle entity = mob._entity();
    // on its first tick the viewers have just got its spawn data
    const bool wasSeen = mob.getLifetimeTicks() > 1;
    EntityDataMap changes;

    auto *beat = entity.try_get<HeartbeatServerComponent>();
    if (const auto *heartbeat = mob._fields<EntityDefinitions::Heartbeat>(ComponentId::Heartbeat)) {
        const int32_t ticks = heartbeatTicks(*heartbeat, mob);
        if (beat == nullptr || beat->mIntervalTicks != ticks) {
            if (beat != nullptr || wasSeen)
                changes.mEntries.push_back(intEntry(HEARTBEAT_INTERVAL_DATA_ID, ticks));
            entity.emplace_or_replace<HeartbeatServerComponent>(HeartbeatServerComponent{ticks});
        }
    } else if (beat != nullptr) {
        entity.remove<HeartbeatServerComponent>();
    }

    auto *state = entity.try_get<AmbientSoundServerComponent>();
    const auto *source = mob._component(ComponentId::AmbientSoundInterval);
    if (source == nullptr) {
        if (state != nullptr)
            entity.remove<AmbientSoundServerComponent>();
    } else {
        const auto &ambient = std::get<EntityDefinitions::AmbientSoundInterval>(source->mFields);
        if (state == nullptr || state->mSource != source->mJson) {
            const bool isNew = state != nullptr || wasSeen;
            state = &entity.emplace_or_replace<AmbientSoundServerComponent>();
            state->mSource = source->mJson;
            state->mEvent = ambientEvent(ambient, mob);
            if (isNew)
                appendAmbient(changes, ambient, state->mEvent);
        } else if (++state->mTicks > ambient.mIntervalTicks) {
            // the event name is picked again once per interval
            state->mTicks = 0;
            const std::string &event = ambientEvent(ambient, mob);
            if (event != state->mEvent) {
                state->mEvent = event;
                changes.mEntries.push_back(stringEntry(AMBIENT_EVENT_DATA_ID, event));
            }
        }
    }

    if (!changes.mEntries.empty())
        owner.sendActorMetadata(mob, changes);
}

void MobAmbientSounds::fillSpawnMetadata(const MobActor &mob, EntityDataMap &metadata) {
    if (const auto *heartbeat = mob._fields<EntityDefinitions::Heartbeat>(ComponentId::Heartbeat)) {
        const auto *beat = mob._entity().try_get<HeartbeatServerComponent>();
        metadata.mEntries.push_back(intEntry(HEARTBEAT_INTERVAL_DATA_ID,
                                             beat != nullptr ? beat->mIntervalTicks : heartbeatTicks(*heartbeat, mob)));
    }

    const auto *source = mob._component(ComponentId::AmbientSoundInterval);
    if (source == nullptr)
        return;
    const auto &ambient = std::get<EntityDefinitions::AmbientSoundInterval>(source->mFields);
    const auto *state = mob._entity().try_get<AmbientSoundServerComponent>();
    const bool isSampled = state != nullptr && state->mSource == source->mJson;
    appendAmbient(metadata, ambient, isSampled ? state->mEvent : ambientEvent(ambient, mob));
}
