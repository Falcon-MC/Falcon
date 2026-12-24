#pragma once

#include "World/Actor/Definition/EntityDefinitions.h"

class Actor;
class MobActor;
class ServerNetworkHandler;

// minecraft:angry: how long the mob stays angry at its target, and the others it calls against it
class MobAnger {
public:
    static void tick(ServerNetworkHandler &owner, MobActor &mob);

    // a strike or a shot of its own makes the mob angry for the whole duration again
    static void restart(MobActor &mob);

private:
    // ally: whoever would go for the target, the mob itself or a mob it calls
    static bool _isWorthIt(ServerNetworkHandler &owner, const EntityDefinitions::Angry &angry, const MobActor &mob,
                           const MobActor &ally, const Actor *target);

    // the target as it is, even one the mob can no longer go for: that calms it
    static Actor *_targetOf(ServerNetworkHandler &owner, const MobActor &mob);

    static void _calm(ServerNetworkHandler &owner, MobActor &mob, const EntityDefinitions::Angry &angry);

    static void _broadcast(ServerNetworkHandler &owner, MobActor &mob, const EntityDefinitions::Angry &angry);
};
