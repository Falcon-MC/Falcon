#include "Protocol/Packets/PlayerSkinPacket.h"

#include "Protocol/NetworkPacketHandler.h"
#include "Protocol/SkinCodec.h"

PlayerSkinPacket::PlayerSkinPacket() = default;

void PlayerSkinPacket::write(BinaryStream &stream, const PacketCodecContext &context) const {
    stream.putUuid(mUuid);
    const std::string noPlayFabId;
    SkinCodec::writeSkin(stream, mSkin, context.getCapabilities().mPlayerListPlayFabId ? nullptr : &noPlayFabId,
                         mClientAuthored);
    stream.putString(mNewSkinName);
    stream.putString(mOldSkinName);
    // nothing follows the names: the client rejects a server update with a trailing trust bool ("read
    // incomplete"); the trust state travels in the skin itself
}

void PlayerSkinPacket::read(ReadOnlyBinaryStream &stream, const PacketCodecContext &context) {
    mUuid = stream.getUuid();
    std::string playFabId;
    mSkin = SkinCodec::readSkin(stream, context.getCapabilities().mPlayerListPlayFabId ? nullptr : &playFabId);
    mNewSkinName = stream.getString();
    mOldSkinName = stream.getString();

    // older clients may still end with a trust bool; read it when present
    mTrustedSkin = !stream.feof() && stream.getBool();
}

void PlayerSkinPacket::handle(const NetworkIdentifier &id, NetworkPacketHandler &handler) const {
    handler.handle(id, *this);
}
