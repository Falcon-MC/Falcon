#include "Protocol/Packets/ServerboundPackSettingChangePacket.h"

#include "Core/Utility/BinaryDataException.h"
#include "Protocol/NetworkPacketHandler.h"

ServerboundPackSettingChangePacket::ServerboundPackSettingChangePacket() = default;

void ServerboundPackSettingChangePacket::write(BinaryStream &stream, const PacketCodecContext &context) const {
    stream.putUuid(mPackId);
    stream.putString(mPackSettingName);

    // a variant: its index, then a float (not the data store's double), a bool, a string or a list of strings
    stream.putUnsignedVarInt((uint32_t) mPackSettingValue.mType);
    switch (mPackSettingValue.mType) {
        case PackSettingValueType::Float:
            stream.putLFloat(mPackSettingValue.mFloatValue);
            break;
        case PackSettingValueType::Bool:
            stream.putBool(mPackSettingValue.mBoolValue);
            break;
        case PackSettingValueType::String:
            stream.putString(mPackSettingValue.mStringValue);
            break;
        case PackSettingValueType::StringArray:
            stream.putArrayLength((uint32_t) mPackSettingValue.mStringArrayValue.size());
            for (const std::string &entry: mPackSettingValue.mStringArrayValue)
                stream.putString(entry);
            break;
    }
}

void ServerboundPackSettingChangePacket::read(ReadOnlyBinaryStream &stream, const PacketCodecContext &context) {
    mPackId = stream.getUuid();
    mPackSettingName = stream.getString();

    mPackSettingValue = PackSettingValue();
    const uint32_t type = stream.getUnsignedVarInt();
    switch (type) {
        case 0:
            mPackSettingValue.mFloatValue = stream.getLFloat();
            break;
        case 1:
            mPackSettingValue.mBoolValue = stream.getBool();
            break;
        case 2:
            mPackSettingValue.mStringValue = stream.getString();
            break;
        case 3: {
            const uint32_t count = stream.getArrayLength();
            if (count > stream.getRemainingLength())
                throw BinaryDataException("Pack setting array does not fit in the packet");
            mPackSettingValue.mStringArrayValue.reserve(count);
            for (uint32_t i = 0; i < count; i++)
                mPackSettingValue.mStringArrayValue.push_back(stream.getString());
            break;
        }
        default:
            throw BinaryDataException("Invalid pack setting value type " + std::to_string(type));
    }
    mPackSettingValue.mType = (PackSettingValueType) type;
}

void ServerboundPackSettingChangePacket::handle(const NetworkIdentifier &id, NetworkPacketHandler &handler) const {
    handler.handle(id, *this);
}
