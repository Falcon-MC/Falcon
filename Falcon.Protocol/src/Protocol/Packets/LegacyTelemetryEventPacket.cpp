#include "Protocol/Packets/LegacyTelemetryEventPacket.h"

#include "Core/Utility/BinaryDataException.h"
#include "Protocol/NetworkPacketHandler.h"

#include <string>

namespace {

    // the event data is its own variant: Falcon fills the first nine, the others go as the empty one
    namespace Payload {
        constexpr uint32_t Achievement = 0;
        constexpr uint32_t Interaction = 1;
        constexpr uint32_t PortalCreated = 2;
        constexpr uint32_t PortalUsed = 3;
        constexpr uint32_t MobKilled = 4;
        constexpr uint32_t CauldronUsed = 5;
        constexpr uint32_t PlayerDied = 6;
        constexpr uint32_t BossKilled = 7;
        constexpr uint32_t SlashCommand = 8;
        constexpr uint32_t MobBorn = 9;
        constexpr uint32_t PoiCauldronUsed = 10;
        constexpr uint32_t ComposterUsed = 11;
        constexpr uint32_t BellUsed = 12;
        constexpr uint32_t ActorDefinition = 13;
        constexpr uint32_t RaidUpdate = 14;
        constexpr uint32_t TargetBlockHit = 15;
        constexpr uint32_t PiglinBarter = 16;
        constexpr uint32_t CopperWaxedOrUnwaxed = 17;
        constexpr uint32_t CodeBuilderRuntimeAction = 18;
        constexpr uint32_t CodeBuilderScoreboard = 19;
        constexpr uint32_t ItemUsed = 20;
        constexpr uint32_t Empty = 21;
    }

    uint32_t toPayloadType(EventDataType type) {
        switch (type) {
            case EventDataType::AchievementAwarded:
                return Payload::Achievement;
            case EventDataType::EntityInteract:
                return Payload::Interaction;
            case EventDataType::PortalBuilt:
                return Payload::PortalCreated;
            case EventDataType::PortalUsed:
                return Payload::PortalUsed;
            case EventDataType::MobKilled:
                return Payload::MobKilled;
            case EventDataType::CauldronUsed:
                return Payload::CauldronUsed;
            case EventDataType::PlayerDied:
                return Payload::PlayerDied;
            case EventDataType::BossKilled:
                return Payload::BossKilled;
            case EventDataType::SlashCommandExecuted:
                return Payload::SlashCommand;
            default:
                return Payload::Empty;
        }
    }

    // payloads Falcon does not keep: read past their fields
    void skipPayload(ReadOnlyBinaryStream &stream, uint32_t payload) {
        switch (payload) {
            case Payload::MobBorn:
                stream.getVarInt();
                stream.getVarInt();
                stream.getUnsignedVarInt();
                break;
            case Payload::PoiCauldronUsed:
            case Payload::ComposterUsed:
                stream.getUnsignedVarInt();
                stream.getVarInt();
                break;
            case Payload::BellUsed:
            case Payload::TargetBlockHit:
            case Payload::CopperWaxedOrUnwaxed:
                stream.getVarInt();
                break;
            case Payload::ActorDefinition:
            case Payload::CodeBuilderRuntimeAction:
                stream.getString();
                break;
            case Payload::RaidUpdate:
                stream.getVarInt();
                stream.getVarInt();
                stream.getBool();
                break;
            case Payload::PiglinBarter:
                stream.getVarInt();
                stream.getBool();
                break;
            case Payload::CodeBuilderScoreboard:
                stream.getString();
                stream.getVarInt();
                break;
            case Payload::ItemUsed:
                stream.getLShort();
                stream.getLInt();
                stream.getLInt();
                stream.getLInt();
                break;
            case Payload::Empty:
                break;
            default:
                throw BinaryDataException("Invalid telemetry event payload " + std::to_string(payload));
        }
    }

    std::string joinBySemicolon(const std::vector<std::string> &values) {
        std::string result;
        for (size_t i = 0; i < values.size(); i++) {
            if (i > 0)
                result += ";";
            result += values[i];
        }
        return result;
    }

    std::vector<std::string> splitBySemicolon(const std::string &value) {
        std::vector<std::string> result;
        size_t start = 0;
        while (true) {
            size_t separator = value.find(';', start);
            if (separator == std::string::npos) {
                result.push_back(value.substr(start));
                break;
            }
            result.push_back(value.substr(start, separator - start));
            start = separator + 1;
        }
        return result;
    }

}

LegacyTelemetryEventPacket::LegacyTelemetryEventPacket() = default;

void LegacyTelemetryEventPacket::write(BinaryStream &stream, const PacketCodecContext &context) const {
    stream.putVarLong(mUniqueActorId);
    stream.putVarInt((int32_t) mEventData.mType);
    stream.putBool(mUsePlayerId);

    const uint32_t payload = toPayloadType(mEventData.mType);
    stream.putUnsignedVarInt(payload);

    switch (payload) {
        case Payload::Achievement:
            stream.putUnsignedVarInt((uint32_t) mEventData.mAchievementId);
            break;
        case Payload::Interaction:
            stream.putVarLong(mEventData.mInteractedActorId);
            stream.putUnsignedVarInt((uint32_t) mEventData.mInteractionType);
            stream.putVarInt(mEventData.mLegacyActorTypeId);
            stream.putVarInt(mEventData.mActorVariant);
            stream.putUnsignedVarInt((uint32_t) mEventData.mPaletteColor);
            break;
        case Payload::PortalCreated:
            stream.putVarInt(mEventData.mDimensionId);
            break;
        case Payload::PortalUsed:
            stream.putVarInt(mEventData.mFromDimensionId);
            stream.putVarInt(mEventData.mToDimensionId);
            break;
        case Payload::MobKilled:
            stream.putVarLong(mEventData.mKillerUniqueActorId);
            stream.putVarLong(mEventData.mVictimUniqueActorId);
            stream.putVarInt(mEventData.mInstigatorChildActorType);
            stream.putVarInt(mEventData.mActorDamageCause);
            stream.putVarInt(mEventData.mVillagerTradeTier);
            stream.putString(mEventData.mVillagerDisplayName);
            break;
        case Payload::CauldronUsed:
            stream.putUnsignedVarInt((uint32_t) mEventData.mColor);
            stream.putVarInt(mEventData.mPotionId);
            stream.putVarInt(mEventData.mFillLevel);
            break;
        case Payload::PlayerDied:
            stream.putVarInt(mEventData.mAttackerActorId);
            stream.putVarInt(mEventData.mInstigatorMobVariant);
            stream.putVarInt(mEventData.mActorDamageCause);
            stream.putBool(mEventData.mDiedInRaid);
            break;
        case Payload::BossKilled:
            stream.putVarLong(mEventData.mBossUniqueActorId);
            stream.putVarInt(mEventData.mPlayerPartySize);
            stream.putVarInt(mEventData.mBossActorType);
            break;
        case Payload::SlashCommand:
            stream.putVarInt(mEventData.mSlashSuccessCount);
            stream.putVarInt(mEventData.mSlashErrorCount);
            stream.putString(mEventData.mSlashCommandName);
            stream.putString(joinBySemicolon(mEventData.mSlashOutputMessages));
            break;
        default:
            break;
    }
}

void LegacyTelemetryEventPacket::read(ReadOnlyBinaryStream &stream, const PacketCodecContext &context) {
    mUniqueActorId = stream.getVarLong();
    mEventData = EventData();
    mEventData.mType = (EventDataType) stream.getVarInt();
    mUsePlayerId = stream.getBool();

    const uint32_t payload = stream.getUnsignedVarInt();
    switch (payload) {
        case Payload::Achievement:
            mEventData.mAchievementId = (int32_t) stream.getUnsignedVarInt();
            break;
        case Payload::Interaction:
            mEventData.mInteractedActorId = stream.getVarLong();
            mEventData.mInteractionType = (int32_t) stream.getUnsignedVarInt();
            mEventData.mLegacyActorTypeId = stream.getVarInt();
            mEventData.mActorVariant = stream.getVarInt();
            mEventData.mPaletteColor = (int32_t) stream.getUnsignedVarInt();
            break;
        case Payload::PortalCreated:
            mEventData.mDimensionId = stream.getVarInt();
            break;
        case Payload::PortalUsed:
            mEventData.mFromDimensionId = stream.getVarInt();
            mEventData.mToDimensionId = stream.getVarInt();
            break;
        case Payload::MobKilled:
            mEventData.mKillerUniqueActorId = stream.getVarLong();
            mEventData.mVictimUniqueActorId = stream.getVarLong();
            mEventData.mInstigatorChildActorType = stream.getVarInt();
            mEventData.mActorDamageCause = stream.getVarInt();
            mEventData.mVillagerTradeTier = stream.getVarInt();
            mEventData.mVillagerDisplayName = stream.getString();
            break;
        case Payload::CauldronUsed:
            mEventData.mColor = (int32_t) stream.getUnsignedVarInt();
            mEventData.mPotionId = stream.getVarInt();
            mEventData.mFillLevel = stream.getVarInt();
            break;
        case Payload::PlayerDied:
            mEventData.mAttackerActorId = stream.getVarInt();
            mEventData.mInstigatorMobVariant = stream.getVarInt();
            mEventData.mActorDamageCause = stream.getVarInt();
            mEventData.mDiedInRaid = stream.getBool();
            break;
        case Payload::BossKilled:
            mEventData.mBossUniqueActorId = stream.getVarLong();
            mEventData.mPlayerPartySize = stream.getVarInt();
            mEventData.mBossActorType = stream.getVarInt();
            break;
        case Payload::SlashCommand:
            mEventData.mSlashSuccessCount = stream.getVarInt();
            mEventData.mSlashErrorCount = stream.getVarInt();
            mEventData.mSlashCommandName = stream.getString();
            mEventData.mSlashOutputMessages = splitBySemicolon(stream.getString());
            break;
        default:
            skipPayload(stream, payload);
            break;
    }
}

void LegacyTelemetryEventPacket::handle(const NetworkIdentifier &id, NetworkPacketHandler &handler) const {
    handler.handle(id, *this);
}
