#pragma once

#include "Protocol/Packet.h"
#include "Protocol/PacketFields.h"

#include <cstdint>
#include <string>

class ServerboundRequestOnlineMusicPlaybackPacket : public LabelledPacket<ServerboundRequestOnlineMusicPlaybackPacket> {
public:
    static const MinecraftPacketIds ID = MinecraftPacketIds::ServerboundRequestOnlineMusicPlayback;

    ServerboundRequestOnlineMusicPlaybackPacket();

    MinecraftPacketIds getId() const override {
        return ID;
    }

    const char *getName() const override {
        return "ServerboundRequestOnlineMusicPlaybackPacket";
    }

    void handle(const NetworkIdentifier &id, NetworkPacketHandler &handler) const override;

    FALCON_FIELD(mRequestId, Wire::LInt)
    uint32_t mRequestId = 0;

    FALCON_FIELD(mSoundEventName, Wire::String, MaxLength{256})
    std::string mSoundEventName;
};
