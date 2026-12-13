#include "Protocol/Packets/EditorNetworkPacket.h"

#include "Protocol/NetworkPacketHandler.h"

EditorNetworkPacket::EditorNetworkPacket() = default;

void EditorNetworkPacket::write(BinaryStream &stream, const PacketCodecContext &context) const {
    stream.putBool(mRouteToManager);
    stream.putString(mRawVariantName);
    stream.putString(mRawVariantData);
}

void EditorNetworkPacket::read(ReadOnlyBinaryStream &stream, const PacketCodecContext &context) {
    mRouteToManager = stream.getBool();
    mRawVariantName = stream.getString();
    mRawVariantData = stream.getString();
}

void EditorNetworkPacket::handle(const NetworkIdentifier &id, NetworkPacketHandler &handler) const {
    handler.handle(id, *this);
}
