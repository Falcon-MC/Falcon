#include "Protocol/Packets/InventoryTransactionPacket.h"

#include "Protocol/NetworkPacketHandler.h"
#include "Protocol/Types/BlockDefinition.h"

InventoryTransactionPacket::InventoryTransactionPacket() = default;

void InventoryTransactionPacket::_writeLegacySlots(BinaryStream &stream, const PacketCodecContext &context,
                                                   const InventoryTransactionPacket &packet) {
    if (packet.mLegacyRequestId < -1 && (packet.mLegacyRequestId & 1) == 0) {
        stream.putBool(true);
        stream.putArrayLength((uint32_t) packet.mLegacySlots.size());
        for (const LegacySetItemSlotData &slot: packet.mLegacySlots) {
            stream.putByte((unsigned char) slot.mContainerId);
            stream.putByteArray(slot.mSlots);
        }
    } else {
        stream.putBool(false);
    }
}

void InventoryTransactionPacket::_readLegacySlots(ReadOnlyBinaryStream &stream, const PacketCodecContext &context,
                                                  InventoryTransactionPacket &packet) {
    if (!stream.getBool() || packet.mLegacyRequestId >= -1 || (packet.mLegacyRequestId & 1) != 0)
        return;

    uint32_t count = stream.getArrayLength();
    packet.mLegacySlots.reserve(count);
    for (uint32_t i = 0; i < count; i++) {
        LegacySetItemSlotData slot;
        slot.mContainerId = stream.getByte();
        slot.mSlots = stream.getByteArray();
        packet.mLegacySlots.push_back(slot);
    }
}

void InventoryTransactionPacket::_writeBlock(BinaryStream &stream, const PacketCodecContext &context,
                                             const std::shared_ptr<BlockDefinition> &block) {
    stream.putUnsignedVarInt(block == nullptr ? 0 : (uint32_t) context.toNetworkBlockId(block->getRuntimeId()));
}

void InventoryTransactionPacket::_readBlock(ReadOnlyBinaryStream &stream, const PacketCodecContext &context,
                                            std::shared_ptr<BlockDefinition> &outBlock) {
    outBlock = context.getBlockDefinitions().getDefinition(
            context.fromNetworkBlockId((int) stream.getUnsignedVarInt()));
}

void InventoryTransactionPacket::handle(const NetworkIdentifier &id, NetworkPacketHandler &handler) const {
    handler.handle(id, *this);
}
