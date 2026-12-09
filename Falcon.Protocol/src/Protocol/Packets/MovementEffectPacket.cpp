#include "Protocol/Packets/MovementEffectPacket.h"

#include "Protocol/NetworkPacketHandler.h"

MovementEffectPacket::MovementEffectPacket() = default;

void MovementEffectPacket::write(BinaryStream &stream, const PacketCodecContext &context) const {
    stream.putUnsignedVarLong(mActorRuntimeId);
    // the game writes the effect type and the duration as signed varints
    stream.putVarInt((int32_t) mEffectType);
    stream.putVarInt((int32_t) mDuration);
    stream.putUnsignedVarLong(mTick);
}

void MovementEffectPacket::read(ReadOnlyBinaryStream &stream, const PacketCodecContext &context) {
    mActorRuntimeId = stream.getUnsignedVarLong();
    mEffectType = (MovementEffectType) stream.getVarInt();
    mDuration = (uint32_t) stream.getVarInt();
    mTick = stream.getUnsignedVarLong();
}

void MovementEffectPacket::handle(const NetworkIdentifier &id, NetworkPacketHandler &handler) const {
    handler.handle(id, *this);
}
