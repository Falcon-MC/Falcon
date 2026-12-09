#include "World/Level/Particle/TeleportTrailParticle.h"

#include "Protocol/Packets/LevelEventGenericPacket.h"

namespace {
    const int32_t PARTICLE_TELEPORT_TRAIL = 2023;
    const float TRAIL_DIRECTION_SCALE = 0.2f;
    const int32_t TRAIL_PARTICLE_COUNT = 128;
}

TeleportTrailParticle::TeleportTrailParticle(const Vector3f &start, const Vector3f &end, float width, float height)
        : Particle(start), mEnd(end), mWidth(width), mHeight(height) {}

// the client spreads the particles over the mob's width and height around the line between the two ends
std::unique_ptr<Packet> TeleportTrailParticle::encode() const {
    std::unique_ptr<LevelEventGenericPacket> packet(new LevelEventGenericPacket());
    packet->mEventId = PARTICLE_TELEPORT_TRAIL;
    packet->mData.putFloat("Startx", mPosition.x);
    packet->mData.putFloat("Starty", mPosition.y);
    packet->mData.putFloat("Startz", mPosition.z);
    packet->mData.putFloat("Endx", mEnd.x);
    packet->mData.putFloat("Endy", mEnd.y);
    packet->mData.putFloat("Endz", mEnd.z);
    packet->mData.putFloat("Variationx", mWidth);
    packet->mData.putFloat("Variationy", mHeight);
    packet->mData.putFloat("DirScale", TRAIL_DIRECTION_SCALE);
    packet->mData.putInt("Count", TRAIL_PARTICLE_COUNT);
    return packet;
}
