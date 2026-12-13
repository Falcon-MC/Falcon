#include "Protocol/Packets/PlayerUpdateEntityOverridesPacket.h"

#include "Core/Utility/BinaryDataException.h"
#include "Protocol/NetworkPacketHandler.h"

#include <string>

namespace {
    // each variant starts with its type tag, an enum without enum-as-value: its lowercase name
    const char *typeName(PlayerUpdateEntityOverrideType type) {
        switch (type) {
            case PlayerUpdateEntityOverrideType::RemoveOverride:
                return "removeoverride";
            case PlayerUpdateEntityOverrideType::SetIntOverride:
                return "setintoverride";
            case PlayerUpdateEntityOverrideType::SetFloatOverride:
                return "setfloatoverride";
            default:
                return "clearoverrides";
        }
    }
}

PlayerUpdateEntityOverridesPacket::PlayerUpdateEntityOverridesPacket() = default;

void PlayerUpdateEntityOverridesPacket::write(BinaryStream &stream, const PacketCodecContext &context) const {
    stream.putVarLong(mActorUniqueId);
    stream.putUnsignedVarInt((uint32_t) mPropertyIndex);
    stream.putUnsignedVarInt((uint32_t) mUpdateType);
    stream.putString(typeName(mUpdateType));

    if (mUpdateType == PlayerUpdateEntityOverrideType::SetIntOverride) {
        stream.putLInt((uint32_t) mIntValue);
    } else if (mUpdateType == PlayerUpdateEntityOverrideType::SetFloatOverride) {
        stream.putLFloat(mFloatValue);
    }
}

void PlayerUpdateEntityOverridesPacket::read(ReadOnlyBinaryStream &stream, const PacketCodecContext &context) {
    mActorUniqueId = stream.getVarLong();
    mPropertyIndex = (int32_t) stream.getUnsignedVarInt();

    const uint32_t variant = stream.getUnsignedVarInt();
    if (variant > (uint32_t) PlayerUpdateEntityOverrideType::SetFloatOverride)
        throw BinaryDataException("Invalid entity override type " + std::to_string(variant));
    mUpdateType = (PlayerUpdateEntityOverrideType) variant;
    stream.getString();

    if (mUpdateType == PlayerUpdateEntityOverrideType::SetIntOverride) {
        mIntValue = (int32_t) stream.getLInt();
    } else if (mUpdateType == PlayerUpdateEntityOverrideType::SetFloatOverride) {
        mFloatValue = stream.getLFloat();
    }
}

void PlayerUpdateEntityOverridesPacket::handle(const NetworkIdentifier &id, NetworkPacketHandler &handler) const {
    handler.handle(id, *this);
}
