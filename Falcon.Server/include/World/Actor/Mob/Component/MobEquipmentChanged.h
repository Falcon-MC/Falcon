#pragma once

class MobActor;
class ServerNetworkHandler;

class MobEquipmentChanged {
public:
    static void tick(ServerNetworkHandler &owner, MobActor &mob);
};
