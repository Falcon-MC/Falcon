#pragma once

#include "World/Level/Particle/Particle.h"

// the particles the game draws along a mob's teleport, from where it stood to the block it landed in
class TeleportTrailParticle : public Particle {
public:
    TeleportTrailParticle(const Vector3f &start, const Vector3f &end, float width, float height);

    std::unique_ptr<Packet> encode() const override;

private:
    Vector3f mEnd;
    float mWidth;
    float mHeight;
};
