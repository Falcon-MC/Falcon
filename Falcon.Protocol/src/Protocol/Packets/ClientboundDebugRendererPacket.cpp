#include "Protocol/Packets/ClientboundDebugRendererPacket.h"

#include "Core/Utility/BinaryDataException.h"
#include "Protocol/NetworkPacketHandler.h"

#include <algorithm>
#include <cmath>

namespace {
    // the type has no enum-as-value option: the game sends its name, registered in lowercase
    const char *typeName(ClientboundDebugRendererType type) {
        switch (type) {
            case ClientboundDebugRendererType::ClearDebugMarkers:
                return "cleardebugmarkers";
            case ClientboundDebugRendererType::AddDebugMarkerCube:
                return "adddebugmarkercube";
            default:
                return "invalid";
        }
    }

    ClientboundDebugRendererType typeFromName(const std::string &name) {
        if (name == "invalid")
            return ClientboundDebugRendererType::Invalid;
        if (name == "cleardebugmarkers")
            return ClientboundDebugRendererType::ClearDebugMarkers;
        if (name == "adddebugmarkercube")
            return ClientboundDebugRendererType::AddDebugMarkerCube;
        throw BinaryDataException("Unknown debug renderer type \"" + name + "\"");
    }

    uint32_t channel(float value) {
        return (uint32_t) std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f);
    }

    float channel(uint32_t argb, int shift) {
        return (float) ((argb >> shift) & 0xff) / 255.0f;
    }
}

ClientboundDebugRendererPacket::ClientboundDebugRendererPacket() = default;

void ClientboundDebugRendererPacket::write(BinaryStream &stream, const PacketCodecContext &context) const {
    stream.putString(typeName(mDebugMarkerType));

    const bool marker = mDebugMarkerType == ClientboundDebugRendererType::AddDebugMarkerCube;
    stream.putOptionalPresent(marker);
    if (!marker)
        return;

    stream.putString(mMarkerText);
    stream.putVector3f(mMarkerPosition);
    // one ARGB int, like the other debug shapes
    stream.putLInt((channel(mMarkerColorAlpha) << 24) | (channel(mMarkerColorRed) << 16)
                   | (channel(mMarkerColorGreen) << 8) | channel(mMarkerColorBlue));
    stream.putLLong((uint64_t) mMarkerDuration);
}

void ClientboundDebugRendererPacket::read(ReadOnlyBinaryStream &stream, const PacketCodecContext &context) {
    mDebugMarkerType = typeFromName(stream.getString());

    if (!stream.getOptionalPresent())
        return;

    mMarkerText = stream.getString();
    mMarkerPosition = stream.getVector3f();
    const uint32_t argb = stream.getLInt();
    mMarkerColorAlpha = channel(argb, 24);
    mMarkerColorRed = channel(argb, 16);
    mMarkerColorGreen = channel(argb, 8);
    mMarkerColorBlue = channel(argb, 0);
    mMarkerDuration = (int64_t) stream.getLLong();
}

void ClientboundDebugRendererPacket::handle(const NetworkIdentifier &id, NetworkPacketHandler &handler) const {
    handler.handle(id, *this);
}
