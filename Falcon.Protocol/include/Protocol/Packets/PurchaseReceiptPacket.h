#pragma once

#include "Protocol/Packet.h"

#include <string>
#include <vector>

class PurchaseReceiptPacket : public Packet {
public:
    static const MinecraftPacketIds ID = MinecraftPacketIds::PurchaseReceipt;

    PurchaseReceiptPacket();

    MinecraftPacketIds getId() const override {
        return ID;
    }

    const char *getName() const override {
        return "PurchaseReceiptPacket";
    }

    void write(BinaryStream &stream, const PacketCodecContext &context) const override;

    void read(ReadOnlyBinaryStream &stream, const PacketCodecContext &context) override;

    void handle(const NetworkIdentifier &id, NetworkPacketHandler &handler) const override;

    std::vector<std::string> mReceipts;
};
