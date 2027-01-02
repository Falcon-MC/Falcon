#include "Protocol/Packets/ServerboundPackSettingChangePacket.h"

#include "Core/Utility/BinaryDataException.h"
#include "Protocol/NetworkPacketHandler.h"

void PackSettingValue::write(BinaryStream &stream) const {
    // a variant: its index, then a float (not the data store's double), a bool, a string or a list of strings
    stream.putUnsignedVarInt((uint32_t) mType);
    switch (mType) {
        case PackSettingValueType::Float:
            stream.putLFloat(mFloatValue);
            break;
        case PackSettingValueType::Bool:
            stream.putBool(mBoolValue);
            break;
        case PackSettingValueType::String:
            stream.putString(mStringValue);
            break;
        case PackSettingValueType::StringArray:
            stream.putArrayLength((uint32_t) mStringArrayValue.size());
            for (const std::string &entry: mStringArrayValue)
                stream.putString(entry);
            break;
    }
}

void PackSettingValue::read(ReadOnlyBinaryStream &stream) {
    *this = PackSettingValue();
    const uint32_t type = stream.getUnsignedVarInt();
    switch (type) {
        case 0:
            mFloatValue = stream.getLFloat();
            break;
        case 1:
            mBoolValue = stream.getBool();
            break;
        case 2:
            mStringValue = stream.getString();
            break;
        case 3: {
            const uint32_t count = stream.getArrayLength();
            if (count > stream.getRemainingLength())
                throw BinaryDataException("Pack setting array does not fit in the packet");
            mStringArrayValue.reserve(count);
            for (uint32_t i = 0; i < count; i++)
                mStringArrayValue.push_back(stream.getString());
            break;
        }
        default:
            throw BinaryDataException("Invalid pack setting value type " + std::to_string(type));
    }
    mType = (PackSettingValueType) type;
}

ServerboundPackSettingChangePacket::ServerboundPackSettingChangePacket() = default;

void ServerboundPackSettingChangePacket::handle(const NetworkIdentifier &id, NetworkPacketHandler &handler) const {
    handler.handle(id, *this);
}
