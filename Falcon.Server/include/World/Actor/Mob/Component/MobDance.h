#pragma once

class Level;
class MobActor;
class ServerNetworkHandler;

// parrots and allays dance to a jukebox that plays close by
class MobDance {
public:
    static bool hearsMusic(Level &level, const MobActor &mob, float range);

    static void tick(ServerNetworkHandler &owner, MobActor &mob, float range);
};
