#include "Protocol/Packets/ClientboundUpdateSoundDataPacket.h"

#include "Protocol/NetworkPacketHandler.h"

namespace {
    // before the update type, the event variant was bound once for each of its seven alternatives
    constexpr int EVERY_UPDATE_COPIES = 7;
}

ClientboundUpdateSoundDataPacket::ClientboundUpdateSoundDataPacket() = default;

void ClientboundUpdateSoundDataPacket::write(BinaryStream &stream, const PacketCodecContext &context) const {
    stream.putLLong((uint64_t) mServerSoundHandle);
    if (!context.getCapabilities().mSoundDataUpdateType) {
        writeEveryUpdate(stream);
        return;
    }
    // a tagged variant: its index, then each alternative's own type tag
    stream.putUnsignedVarInt((uint32_t) mType);
    stream.putByte((unsigned char) mType);
    writeEventData(stream);
}

void ClientboundUpdateSoundDataPacket::read(ReadOnlyBinaryStream &stream, const PacketCodecContext &context) {
    mServerSoundHandle = (int64_t) stream.getLLong();
    if (!context.getCapabilities().mSoundDataUpdateType) {
        readEveryUpdate(stream);
        return;
    }
    stream.getUnsignedVarInt();
    mType = (SoundDataUpdateType) stream.getByte();
    readEventData(stream);
}

void ClientboundUpdateSoundDataPacket::writeEventData(BinaryStream &stream) const {
    switch (mType) {
        case SoundDataUpdateType::SetVolume:
            stream.putLFloat(mVolume.mVolume);
            break;
        case SoundDataUpdateType::SetPitch:
            stream.putLFloat(mPitch.mPitch);
            break;
        case SoundDataUpdateType::Fade:
            stream.putLFloat(mFade.mDuration);
            stream.putLFloat(mFade.mTargetVolume);
            break;
        case SoundDataUpdateType::SeekTo:
            stream.putLFloat(mSeekTo.mSeconds);
            break;
        default:
            break;
    }
}

void ClientboundUpdateSoundDataPacket::readEventData(ReadOnlyBinaryStream &stream) {
    switch (mType) {
        case SoundDataUpdateType::SetVolume:
            mVolume.mVolume = stream.getLFloat();
            break;
        case SoundDataUpdateType::SetPitch:
            mPitch.mPitch = stream.getLFloat();
            break;
        case SoundDataUpdateType::Fade:
            mFade.mDuration = stream.getLFloat();
            mFade.mTargetVolume = stream.getLFloat();
            break;
        case SoundDataUpdateType::SeekTo:
            mSeekTo.mSeconds = stream.getLFloat();
            break;
        default:
            break;
    }
}

void ClientboundUpdateSoundDataPacket::writeEveryUpdate(BinaryStream &stream) const {
    for (int copy = 0; copy < EVERY_UPDATE_COPIES; copy++) {
        stream.putUnsignedVarInt((uint32_t) mType);
        writeEventData(stream);
    }
}

void ClientboundUpdateSoundDataPacket::readEveryUpdate(ReadOnlyBinaryStream &stream) {
    for (int copy = 0; copy < EVERY_UPDATE_COPIES; copy++) {
        mType = (SoundDataUpdateType) stream.getUnsignedVarInt();
        readEventData(stream);
    }
}

void ClientboundUpdateSoundDataPacket::handle(const NetworkIdentifier &id, NetworkPacketHandler &handler) const {
    handler.handle(id, *this);
}
