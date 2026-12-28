#include "Falcon/Plugin/PluginApiHelpers.h"
#include "Falcon/Plugin/PluginEvent.h"
#include "Falcon/Plugin/PluginServerApi.h"
#include "Protocol/Types/ItemStack.h"
#include "World/Actor/Definition/KnockbackRules.h"

#include "Core/Json/Json.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <string>

using namespace PluginApiHelpers;

namespace {
    FalconEventType eventType(FalconEvent *target) {
        return event(target)->mType;
    }

    int eventIsCancellable(FalconEvent *target) {
        return event(target)->mCancellable ? 1 : 0;
    }

    int eventIsCancelled(FalconEvent *target) {
        return event(target)->mCancelled ? 1 : 0;
    }

    void eventSetCancelled(FalconEvent *target, int cancelled) {
        PluginEvent *source = event(target);
        if (source->mMonitor || !source->mCancellable)
            return;
        source->mCancelled = cancelled != 0;
    }

    FalconPlayer *eventPlayer(FalconEvent *target) {
        return toHandle(event(target)->mPlayer);
    }

    const char *eventMessage(FalconEvent *target) {
        PluginEvent *source = event(target);
        if (source->mMessage == nullptr)
            return nullptr;
        return hold(*source->mMessage);
    }

    void eventSetMessage(FalconEvent *target, const char *message) {
        PluginEvent *source = event(target);
        if (source->mMonitor || source->mMessage == nullptr || message == nullptr)
            return;
        *source->mMessage = message;
        source->mMessageDefault = false;
    }

    int eventMessageIsDefault(FalconEvent *target) {
        return event(target)->mMessageDefault ? 1 : 0;
    }

    FalconEntity *eventEntity(FalconEvent *target) {
        return toHandle(event(target)->mEntity);
    }

    FalconEntity *eventAttacker(FalconEvent *target) {
        return toHandle(event(target)->mAttacker);
    }

    FalconBlockPos eventBlockPosition(FalconEvent *target) {
        const Vector3i &position = event(target)->mBlockPosition;
        return FalconBlockPos{position.x, position.y, position.z};
    }

    uint32_t eventBlockFace(FalconEvent *target) {
        return event(target)->mBlockFace;
    }

    const char *eventBlockName(FalconEvent *target) {
        return hold(event(target)->mBlockName);
    }

    double eventAmount(FalconEvent *target) {
        return event(target)->mAmount;
    }

    void eventSetAmount(FalconEvent *target, double amount) {
        PluginEvent *source = event(target);
        if (source->mMonitor)
            return;
        if (source->mType == FALCON_EVENT_ANVIL_USE) {
            const bool valid = amount >= 0 && amount <= std::numeric_limits<int32_t>::max()
                               && amount == std::trunc(amount);
            source->mAmount = valid ? amount : -1.0;
            return;
        }
        if (!std::isfinite(amount))
            return;
        if (source->mType == FALCON_EVENT_PLAYER_LOGIN_ATTEMPT) {
            // a later listener cannot waive a requirement set by the server or an earlier listener
            source->mState = source->mState || amount != 0.0;
            amount = source->mState ? 1.0 : 0.0;
        }
        source->mAmount = amount;
    }

    const char *eventCause(FalconEvent *target) {
        return hold(event(target)->mCause);
    }

    FalconVec3 eventFrom(FalconEvent *target) {
        const Vector3f &position = event(target)->mFrom;
        return FalconVec3{position.x, position.y, position.z};
    }

    FalconVec3 eventTo(FalconEvent *target) {
        const Vector3f &position = event(target)->mTo;
        return FalconVec3{position.x, position.y, position.z};
    }

    void eventSetTo(FalconEvent *target, FalconVec3 position) {
        PluginEvent *source = event(target);
        if (source->mMonitor || !std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z))
            return;
        source->mTo = Vector3f((float) position.x, (float) position.y, (float) position.z);
        source->mToChanged = true;
    }

    FalconItem *eventItem(FalconEvent *target) {
        return toHandle(event(target)->mItem);
    }

    uint32_t eventPacketId(FalconEvent *target) {
        return event(target)->mPacketId;
    }

    const uint8_t *eventPacketData(FalconEvent *target, uint32_t *length) {
        PluginEvent *source = event(target);
        if (source->mPacketData == nullptr) {
            if (length != nullptr)
                *length = 0;
            return nullptr;
        }
        if (length != nullptr)
            *length = (uint32_t) source->mPacketData->size();
        return reinterpret_cast<const uint8_t *>(source->mPacketData->data());
    }

    void eventSetPacketData(FalconEvent *target, const uint8_t *data, uint32_t length) {
        PluginEvent *source = event(target);
        if (source->mMonitor || source->mPacketData == nullptr || source->mPacketReadOnly)
            return;
        if (data == nullptr) {
            source->mPacketData->clear();
            return;
        }
        source->mPacketData->assign(reinterpret_cast<const char *>(data), length);
    }

    FalconLevel *eventLevel(FalconEvent *target) {
        return toHandle(event(target)->mLevel);
    }

    int eventSetTeleportLevel(FalconEvent *target, FalconLevel *destination) {
        PluginEvent *source = event(target);
        if (source->mMonitor || source->mLevel == nullptr || destination == nullptr
            || (source->mType != FALCON_EVENT_PLAYER_TELEPORT && source->mType != FALCON_EVENT_ENTITY_TELEPORT))
            return 0;
        source->mLevel = level(destination);
        return 1;
    }

    FalconEntity *eventTarget(FalconEvent *target) {
        return toHandle(event(target)->mTarget);
    }

    FalconVec3 eventPosition(FalconEvent *target) {
        const Vector3f &position = event(target)->mPosition;
        return FalconVec3{position.x, position.y, position.z};
    }

    uint32_t eventBlockCount(FalconEvent *target) {
        const PluginEvent *source = event(target);
        if (source->mBlocks == nullptr)
            return 0;
        return (uint32_t) source->mBlocks->size();
    }

    FalconBlockPos eventBlockAt(FalconEvent *target, uint32_t index) {
        const PluginEvent *source = event(target);
        if (source->mBlocks == nullptr || index >= source->mBlocks->size())
            return FalconBlockPos{0, 0, 0};

        const Vector3i &position = (*source->mBlocks)[index];
        return FalconBlockPos{position.x, position.y, position.z};
    }

    void eventSetBlocks(FalconEvent *target, const FalconBlockPos *positions, uint32_t count) {
        PluginEvent *source = event(target);
        if (source->mMonitor || source->mBlocks == nullptr || source->mBlocksReadOnly)
            return;

        source->mBlocksReplaced = true;
        source->mBlocks->clear();
        if (positions == nullptr)
            return;

        source->mBlocks->reserve(count);
        for (uint32_t index = 0; index < count; ++index) {
            source->mBlocks->emplace_back(positions[index].x, positions[index].y, positions[index].z);
        }
    }

    FalconGameMode eventGameMode(FalconEvent *target) {
        return (FalconGameMode) event(target)->mGameMode;
    }

    FalconGameMode eventPreviousGameMode(FalconEvent *target) {
        return (FalconGameMode) event(target)->mPreviousGameMode;
    }

    FalconDimension eventDimension(FalconEvent *target) {
        return event(target)->mDimension;
    }

    FalconDimension eventPreviousDimension(FalconEvent *target) {
        return event(target)->mPreviousDimension;
    }

    uint64_t eventTick(FalconEvent *target) {
        return event(target)->mTick;
    }

    const char *eventSourceContainer(FalconEvent *target) {
        return hold(event(target)->mSourceContainer);
    }

    int32_t eventSourceSlot(FalconEvent *target) {
        return event(target)->mSourceSlot;
    }

    const char *eventDestinationContainer(FalconEvent *target) {
        return hold(event(target)->mDestinationContainer);
    }

    int32_t eventDestinationSlot(FalconEvent *target) {
        return event(target)->mDestinationSlot;
    }

    int eventState(FalconEvent *target) {
        return event(target)->mState ? 1 : 0;
    }

    double eventPreviousAmount(FalconEvent *target) {
        return event(target)->mPreviousAmount;
    }

    const char *eventPreviousBlockName(FalconEvent *target) {
        return hold(event(target)->mPreviousBlockName);
    }

    int32_t eventChunkX(FalconEvent *target) {
        return event(target)->mChunkX;
    }

    int32_t eventChunkZ(FalconEvent *target) {
        return event(target)->mChunkZ;
    }

    FalconItem *eventResult(FalconEvent *target) {
        return toHandle(event(target)->mResult);
    }

    void eventSetResult(FalconEvent *target, FalconItem *result) {
        PluginEvent *source = event(target);
        if (source->mMonitor || source->mResultReadOnly || result == nullptr)
            return;
        if (ItemStack *output = PluginApiGuard::writableItem(toHandle(source->mResult)))
            *output = *item(result);
    }

    const char *eventWorldName(FalconEvent *target) {
        return hold(event(target)->mWorldName);
    }

    const char *eventPreviousWorldName(FalconEvent *target) {
        return hold(event(target)->mPreviousWorldName);
    }

    const char *eventAddress(FalconEvent *target) {
        return hold(event(target)->mAddress);
    }

    const char *eventTransport(FalconEvent *target) {
        return hold(event(target)->mTransport);
    }

    uint64_t eventClientGuid(FalconEvent *target) {
        return event(target)->mClientGuid;
    }

    uint32_t eventMtuSize(FalconEvent *target) {
        return event(target)->mMtuSize;
    }

    const char *eventClientData(FalconEvent *target) {
        const std::string *clientData = event(target)->mClientData;
        return hold(clientData != nullptr ? *clientData : std::string());
    }

    uint32_t eventFormId(FalconEvent *target) {
        return event(target)->mFormId;
    }

    int eventEffect(FalconEvent *target, FalconEffect *out) {
        const PluginEvent *source = event(target);
        if (!source->mHasEffect || out == nullptr)
            return 0;
        *out = source->mEffect;
        return 1;
    }

    const char *eventFormResponse(FalconEvent *target) {
        return hold(event(target)->mFormResponse);
    }

    const char *eventClientDataField(FalconEvent *target, const char *key) {
        const std::string *clientData = event(target)->mClientData;
        if (clientData == nullptr || key == nullptr)
            return hold(std::string());

        const std::unique_ptr<json::Value> root = json::parse(*clientData);
        const json::Value *value = root != nullptr ? root->get(key) : nullptr;
        if (value == nullptr)
            return hold(std::string());

        switch (value->mType) {
            case json::Value::Type::String:
                return hold(value->mString);
            case json::Value::Type::Boolean:
                return hold(value->mBoolean ? "true" : "false");
            case json::Value::Type::Number: {
                const double number = value->mNumber;
                if (std::floor(number) == number && std::fabs(number) < 9.0e15)
                    return hold(std::to_string((long long) number));
                return hold(std::to_string(number));
            }
            default:
                return hold(std::string());
        }
    }
}

namespace {
    uint32_t eventDropCount(FalconEvent *target) {
        const PluginEvent *source = event(target);
        return source->mDrops == nullptr ? 0 : (uint32_t) source->mDrops->size();
    }

    FalconItem *eventDropAt(FalconEvent *target, uint32_t index) {
        PluginEvent *source = event(target);
        if (source->mDrops == nullptr || index >= source->mDrops->size())
            return nullptr;
        return toHandle(&(*source->mDrops)[index]);
    }

    void eventSetDrops(FalconEvent *target, FalconItem *const *items, uint32_t count) {
        PluginEvent *source = event(target);
        if (source->mType == FALCON_EVENT_CRAFT_ITEM || source->mDrops == nullptr
            || (items == nullptr && count > 0) || !PluginApiGuard::canReplaceDrops(*source))
            return;
        std::vector<ItemStack> drops;
        drops.reserve(count);
        for (uint32_t index = 0; index < count; ++index) {
            if (items[index] == nullptr)
                continue;
            if (!PluginApiGuard::isLive(items[index])) {
                PluginApiGuard::refuse("eventSetDrops", PluginApiGuard::Refusal::StaleHandle);
                continue;
            }
            if (!item(items[index])->isAir())
                drops.push_back(*item(items[index]));
        }
        *source->mDrops = std::move(drops);
        source->mDropsReplaced = true;
    }

    int32_t eventExperience(FalconEvent *target) {
        const PluginEvent *source = event(target);
        return source->mExperience == nullptr ? 0 : *source->mExperience;
    }

    void eventSetExperience(FalconEvent *target, int32_t experience) {
        PluginEvent *source = event(target);
        if (!source->mMonitor && source->mExperience != nullptr)
            *source->mExperience = std::max(0, experience);
    }

    int eventKeepInventory(FalconEvent *target) {
        const PluginEvent *source = event(target);
        return source->mKeepInventory != nullptr && *source->mKeepInventory ? 1 : 0;
    }

    void eventSetKeepInventory(FalconEvent *target, int keepInventory) {
        PluginEvent *source = event(target);
        if (!source->mMonitor && source->mKeepInventory != nullptr)
            *source->mKeepInventory = keepInventory != 0;
    }

    int eventKeepExperience(FalconEvent *target) {
        const PluginEvent *source = event(target);
        return source->mKeepExperience != nullptr && *source->mKeepExperience ? 1 : 0;
    }

    void eventSetKeepExperience(FalconEvent *target, int keepExperience) {
        PluginEvent *source = event(target);
        if (!source->mMonitor && source->mKeepExperience != nullptr)
            *source->mKeepExperience = keepExperience != 0;
    }

    int eventKnockback(FalconEvent *target, float *horizontal, float *vertical) {
        const PluginEvent *source = event(target);
        if (source->mKnockback == nullptr)
            return 0;
        if (horizontal != nullptr)
            *horizontal = source->mKnockback->mHorizontal;
        if (vertical != nullptr)
            *vertical = source->mKnockback->mVertical;
        return 1;
    }

    void eventSetKnockback(FalconEvent *target, float horizontal, float vertical) {
        PluginEvent *source = event(target);
        if (source->mMonitor || source->mKnockback == nullptr)
            return;
        if (!std::isfinite(horizontal) || !std::isfinite(vertical))
            return;
        source->mKnockback->mHorizontal = std::max(0.0f, horizontal);
        source->mKnockback->mVertical = std::max(0.0f, vertical);
        source->mKnockback->mOverridden = true;
    }

    int32_t eventImmunityTicks(FalconEvent *target) {
        const PluginEvent *source = event(target);
        return source->mImmunityTicks == nullptr ? -1 : *source->mImmunityTicks;
    }

    void eventSetImmunityTicks(FalconEvent *target, int32_t ticks) {
        PluginEvent *source = event(target);
        if (!source->mMonitor && source->mImmunityTicks != nullptr)
            *source->mImmunityTicks = std::max(0, ticks);
    }
}

void PluginServerApi::fillEvents(FalconServerApi &api) {
    api.eventType = FALCON_API_GUARD(eventType);
    api.eventIsCancellable = FALCON_API_GUARD(eventIsCancellable);
    api.eventIsCancelled = FALCON_API_GUARD(eventIsCancelled);
    api.eventSetCancelled = FALCON_API_GUARD(eventSetCancelled);
    api.eventPlayer = FALCON_API_GUARD(eventPlayer);
    api.eventMessage = FALCON_API_GUARD(eventMessage);
    api.eventSetMessage = FALCON_API_GUARD(eventSetMessage);
    api.eventMessageIsDefault = FALCON_API_GUARD(eventMessageIsDefault);
    api.eventEntity = FALCON_API_GUARD(eventEntity);
    api.eventAttacker = FALCON_API_GUARD(eventAttacker);
    api.eventBlockPosition = FALCON_API_GUARD(eventBlockPosition);
    api.eventBlockFace = FALCON_API_GUARD(eventBlockFace);
    api.eventBlockName = FALCON_API_GUARD(eventBlockName);
    api.eventAmount = FALCON_API_GUARD(eventAmount);
    api.eventSetAmount = FALCON_API_GUARD(eventSetAmount);
    api.eventCause = FALCON_API_GUARD(eventCause);
    api.eventFrom = FALCON_API_GUARD(eventFrom);
    api.eventTo = FALCON_API_GUARD(eventTo);
    api.eventSetTo = FALCON_API_GUARD(eventSetTo);
    api.eventItem = FALCON_API_GUARD(eventItem);
    api.eventPacketId = FALCON_API_GUARD(eventPacketId);
    api.eventPacketData = FALCON_API_GUARD(eventPacketData);
    api.eventSetPacketData = FALCON_API_GUARD(eventSetPacketData);
    api.eventLevel = FALCON_API_GUARD(eventLevel);
    api.eventSetTeleportLevel = FALCON_API_GUARD(eventSetTeleportLevel);
    api.eventTarget = FALCON_API_GUARD(eventTarget);
    api.eventPosition = FALCON_API_GUARD(eventPosition);
    api.eventBlockCount = FALCON_API_GUARD(eventBlockCount);
    api.eventBlockAt = FALCON_API_GUARD(eventBlockAt);
    api.eventSetBlocks = FALCON_API_GUARD(eventSetBlocks);
    api.eventGameMode = FALCON_API_GUARD(eventGameMode);
    api.eventPreviousGameMode = FALCON_API_GUARD(eventPreviousGameMode);
    api.eventDimension = FALCON_API_GUARD(eventDimension);
    api.eventPreviousDimension = FALCON_API_GUARD(eventPreviousDimension);
    api.eventTick = FALCON_API_GUARD(eventTick);
    api.eventSourceContainer = FALCON_API_GUARD(eventSourceContainer);
    api.eventSourceSlot = FALCON_API_GUARD(eventSourceSlot);
    api.eventDestinationContainer = FALCON_API_GUARD(eventDestinationContainer);
    api.eventDestinationSlot = FALCON_API_GUARD(eventDestinationSlot);
    api.eventState = FALCON_API_GUARD(eventState);
    api.eventPreviousAmount = FALCON_API_GUARD(eventPreviousAmount);
    api.eventPreviousBlockName = FALCON_API_GUARD(eventPreviousBlockName);
    api.eventChunkX = FALCON_API_GUARD(eventChunkX);
    api.eventChunkZ = FALCON_API_GUARD(eventChunkZ);
    api.eventResult = FALCON_API_GUARD(eventResult);
    api.eventSetResult = FALCON_API_GUARD(eventSetResult);
    api.eventWorldName = FALCON_API_GUARD(eventWorldName);
    api.eventPreviousWorldName = FALCON_API_GUARD(eventPreviousWorldName);
    api.eventAddress = FALCON_API_GUARD(eventAddress);
    api.eventTransport = FALCON_API_GUARD(eventTransport);
    api.eventClientGuid = FALCON_API_GUARD(eventClientGuid);
    api.eventMtuSize = FALCON_API_GUARD(eventMtuSize);
    api.eventClientData = FALCON_API_GUARD(eventClientData);
    api.eventClientDataField = FALCON_API_GUARD(eventClientDataField);
    api.eventFormId = FALCON_API_GUARD(eventFormId);
    api.eventFormResponse = FALCON_API_GUARD(eventFormResponse);
    api.eventEffect = FALCON_API_GUARD(eventEffect);
    api.eventDropCount = FALCON_API_GUARD(eventDropCount);
    api.eventDropAt = FALCON_API_GUARD(eventDropAt);
    api.eventSetDrops = FALCON_API_GUARD(eventSetDrops);
    api.eventExperience = FALCON_API_GUARD(eventExperience);
    api.eventSetExperience = FALCON_API_GUARD(eventSetExperience);
    api.eventKeepInventory = FALCON_API_GUARD(eventKeepInventory);
    api.eventSetKeepInventory = FALCON_API_GUARD(eventSetKeepInventory);
    api.eventKeepExperience = FALCON_API_GUARD(eventKeepExperience);
    api.eventSetKeepExperience = FALCON_API_GUARD(eventSetKeepExperience);
    api.eventKnockback = FALCON_API_GUARD(eventKnockback);
    api.eventSetKnockback = FALCON_API_GUARD(eventSetKnockback);
    api.eventImmunityTicks = FALCON_API_GUARD_OR(eventImmunityTicks, -1);
    api.eventSetImmunityTicks = FALCON_API_GUARD(eventSetImmunityTicks);
}
