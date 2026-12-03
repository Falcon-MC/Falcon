#pragma once

class MobActor;
class ServerNetworkHandler;

class LookedAtSensor {
public:
    void tick(ServerNetworkHandler &owner, MobActor &mob);
};
