#pragma once

#include "Core/Math/Vector3f.h"
#include "World/Level/Block/BlockClip.h"

#include <optional>

class Actor;
class ServerActor;
class ServerNetworkHandler;

// what a projectile met: an actor or a player, else the block its way ends at
struct ProjectileHit {
    Vector3f mPosition;
    Actor *mTarget = nullptr;
    std::optional<BlockClipHit> mBlock;
};

// what a hit does to its target, to the place and to the projectile
class ProjectileHitSystem {
public:
    // the effects of on_hit, then the projectile's end: used up, planted, thrown back, or sent back by a shield.
    // true once it is used up
    static bool strike(ServerNetworkHandler &owner, ServerActor &projectile, const ProjectileHit &hit);

    // the explosion the hit's definition_event added goes off the tick after, its fuse being 0
    static void explodeHeld(ServerNetworkHandler &owner, ServerActor &projectile);
};
