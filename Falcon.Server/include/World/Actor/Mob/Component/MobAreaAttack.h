#pragma once

class Actor;
class MobActor;
class ServerNetworkHandler;

// minecraft:area_attack: hurts what the entity filter accepts inside the box grown by damage_range
class MobAreaAttack {
public:
    static void tick(ServerNetworkHandler &owner, MobActor &mob);

private:
    static void _attack(ServerNetworkHandler &owner, MobActor &mob, Actor &target);
};
