#include "Protocol/Packets/LoginPacket.h"

#include "Protocol/NetworkPacketHandler.h"

#include <algorithm>

namespace {
    // a login carries base64 images inside a base64-encoded JWT: up to 2 MiB of cosmetics need about 3.56 MiB
    // before JSON fields, the signature and the identity envelope
    constexpr size_t MAX_LOGIN_REQUEST_BYTES = 4 * 1024 * 1024;
    constexpr size_t JWT_LENGTH_BYTES = 2 * sizeof(uint32_t);
}

LoginPacket::LoginPacket()
        : mProtocolVersion(0) {}

void LoginPacket::write(BinaryStream &stream, const PacketCodecContext &context) const {
    stream.putInt((uint32_t) mProtocolVersion);

    // both jwts live inside a single length prefixed blob, each with its own little endian length
    BinaryStream body;
    body.putLInt((uint32_t) mAuthJwt.size());
    body.put(mAuthJwt);
    body.putLInt((uint32_t) mClientJwt.size());
    body.put(mClientJwt);

    stream.putByteArray(body.getBuffer());
}

void LoginPacket::read(ReadOnlyBinaryStream &stream, const PacketCodecContext &context) {
    mProtocolVersion = stream.getSignedInt();

    const size_t defaultLimit = EncodingSettings::getDefault().mMaxByteArraySize;
    const size_t arrayLimit = stream.getEncodingSettings().mMaxByteArraySize;
    const size_t requestLimit = arrayLimit < defaultLimit ? arrayLimit : MAX_LOGIN_REQUEST_BYTES;
    const size_t bodyLength = stream.getUnsignedVarInt();
    if (bodyLength < JWT_LENGTH_BYTES || bodyLength > requestLimit || bodyLength > stream.getRemainingLength())
        throw BinaryDataException("Invalid login request length");

    const size_t authLength = stream.getLInt();
    if (authLength > std::min(arrayLimit, defaultLimit) || authLength > bodyLength - JWT_LENGTH_BYTES)
        throw BinaryDataException("Invalid login authentication data length");
    mAuthJwt = stream.get(authLength);

    const size_t clientLength = stream.getLInt();
    if (clientLength != bodyLength - JWT_LENGTH_BYTES - authLength)
        throw BinaryDataException("Invalid login client data length");
    mClientJwt = stream.get(clientLength);
}

void LoginPacket::handle(const NetworkIdentifier &id, NetworkPacketHandler &handler) const {
    handler.handle(id, *this);
}
