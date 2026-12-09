#include "Protocol/Packets/PlayerVideoCapturePacket.h"

#include "Core/Utility/BinaryDataException.h"
#include "Protocol/NetworkPacketHandler.h"

#include <string>

namespace {
    // variant index of the action: start first, unlike PlayerVideoCaptureAction
    const uint32_t START_VARIANT = 0;
    const uint32_t STOP_VARIANT = 1;

    void writeAction(BinaryStream &stream, bool start, int32_t frameRate, const std::string &filePrefix) {
        stream.putUnsignedVarInt(start ? START_VARIANT : STOP_VARIANT);
        if (!start)
            return;
        stream.putLInt((uint32_t) frameRate);
        stream.putString(filePrefix);
    }

    void readAction(ReadOnlyBinaryStream &stream, PlayerVideoCaptureAction &action, int32_t &frameRate,
                    std::string &filePrefix) {
        const uint32_t variant = stream.getUnsignedVarInt();
        if (variant == START_VARIANT) {
            action = PlayerVideoCaptureAction::StartVideoCapture;
            frameRate = (int32_t) stream.getLInt();
            filePrefix = stream.getString();
        } else if (variant == STOP_VARIANT) {
            action = PlayerVideoCaptureAction::StopVideoCapture;
        } else {
            throw BinaryDataException("Invalid video capture action " + std::to_string(variant));
        }
    }
}

PlayerVideoCapturePacket::PlayerVideoCapturePacket() = default;

// the game binds the same action variant twice, so the whole action is written and read twice
void PlayerVideoCapturePacket::write(BinaryStream &stream, const PacketCodecContext &context) const {
    const bool start = mAction == PlayerVideoCaptureAction::StartVideoCapture;
    writeAction(stream, start, mFrameRate, mFilePrefix);
    writeAction(stream, start, mFrameRate, mFilePrefix);
}

void PlayerVideoCapturePacket::read(ReadOnlyBinaryStream &stream, const PacketCodecContext &context) {
    readAction(stream, mAction, mFrameRate, mFilePrefix);
    readAction(stream, mAction, mFrameRate, mFilePrefix);
}

void PlayerVideoCapturePacket::handle(const NetworkIdentifier &id, NetworkPacketHandler &handler) const {
    handler.handle(id, *this);
}
