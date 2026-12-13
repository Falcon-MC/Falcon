#pragma once

#include "Core/Utility/UUID.h"
#include "Protocol/Packet.h"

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
};

class ServerboundPackSettingChangePacket : public Packet {
public:
    static const MinecraftPacketIds ID = MinecraftPacketIds::ServerboundPackSettingChange;

    ServerboundPackSettingChangePacket();

    MinecraftPacketIds getId() const override {
        return ID;
    }

    const char *getName() const override {
        return "ServerboundPackSettingChangePacket";
    }

    void write(BinaryStream &stream, const PacketCodecContext &context) const override;

    void read(ReadOnlyBinaryStream &stream, const PacketCodecContext &context) override;

    void handle(const NetworkIdentifier &id, NetworkPacketHandler &handler) const override;

    Uuid mPackId;
    std::string mPackSettingName;
    PackSettingValue mPackSettingValue;
};
