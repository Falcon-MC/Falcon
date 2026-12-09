#include "Protocol/Packets/ServerPresenceInfoPacket.h"

#include "Protocol/NetworkPacketHandler.h"

ServerPresenceInfoPacket::ServerPresenceInfoPacket() = default;

void ServerPresenceInfoPacket::write(BinaryStream &stream, const PacketCodecContext &context) const {
    stream.putOptionalPresent(mHasPresenceConfiguration);
    if (!mHasPresenceConfiguration)
        return;

    // the same presence configuration as the start game's join info: only an optional rich presence id
    stream.putOptionalPresent(mPresenceConfiguration.mHasRichPresenceId);
    if (mPresenceConfiguration.mHasRichPresenceId)
        stream.putString(mPresenceConfiguration.mRichPresenceId);
}

void ServerPresenceInfoPacket::read(ReadOnlyBinaryStream &stream, const PacketCodecContext &context) {
    mHasPresenceConfiguration = stream.getOptionalPresent();
    if (!mHasPresenceConfiguration)
        return;

    mPresenceConfiguration = PresenceConfiguration();
    mPresenceConfiguration.mHasRichPresenceId = stream.getOptionalPresent();
    if (mPresenceConfiguration.mHasRichPresenceId)
        mPresenceConfiguration.mRichPresenceId = stream.getString();
}

void ServerPresenceInfoPacket::handle(const NetworkIdentifier &id, NetworkPacketHandler &handler) const {
    handler.handle(id, *this);
}
