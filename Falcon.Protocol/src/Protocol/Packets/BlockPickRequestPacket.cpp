#include "Protocol/Packets/BlockPickRequestPacket.h"

#include "Protocol/NetworkPacketHandler.h"

BlockPickRequestPacket::BlockPickRequestPacket()
        : mAddUserData(false), mMaxSlots(0) {}

void BlockPickRequestPacket::write(BinaryStream &stream, const PacketCodecContext &context) const {
    stream.putVector3i(mBlockPosition);
    stream.putBool(mAddUserData);
    stream.putByte((unsigned char) mMaxSlots);
}

void BlockPickRequestPacket::read(ReadOnlyBinaryStream &stream, const PacketCodecContext &context) {
    mBlockPosition = stream.getVector3i();
    mAddUserData = stream.getBool();
    mMaxSlots = stream.getByte();
}

void BlockPickRequestPacket::handle(const NetworkIdentifier &id, NetworkPacketHandler &handler) const {
    handler.handle(id, *this);
}
