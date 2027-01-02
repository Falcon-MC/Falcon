#pragma once

#include "Core/Utility/UUID.h"
#include "Protocol/Packet.h"
#include "Protocol/PacketFields.h"

#include <string>
#include <vector>

enum class PackSettingValueType {
    Float,
    Bool,
    String,
    StringArray,
};

class PackSettingValue {
public:
    PackSettingValueType mType = PackSettingValueType::Float;
    float mFloatValue = 0.0f;
    bool mBoolValue = false;
    std::string mStringValue;
    std::vector<std::string> mStringArrayValue;

    void write(BinaryStream &stream) const;

    void read(ReadOnlyBinaryStream &stream);
};

class ServerboundPackSettingChangePacket : public LabelledPacket<ServerboundPackSettingChangePacket> {
public:
    static const MinecraftPacketIds ID = MinecraftPacketIds::ServerboundPackSettingChange;

    ServerboundPackSettingChangePacket();

    MinecraftPacketIds getId() const override {
        return ID;
    }

    const char *getName() const override {
        return "ServerboundPackSettingChangePacket";
    }

    void handle(const NetworkIdentifier &id, NetworkPacketHandler &handler) const override;

    FALCON_FIELD(mPackId, Wire::Uuid)
    Uuid mPackId;

    FALCON_FIELD(mPackSettingName, Wire::String, MaxLength{128})
    std::string mPackSettingName;

    FALCON_FIELD(mPackSettingValue, Wire::Struct)
    PackSettingValue mPackSettingValue;
};
