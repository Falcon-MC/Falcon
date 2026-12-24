#pragma once

class ServerNetworkHandler;
class ServerPlayer;

// a wind burst that spares the fall: it counts from where the burst threw the player
class PostImpulseFallDamageSystem {
public:
    static void start(ServerPlayer &player);

    // what is left of the fall for a landing here
    static float fallDistance(const ServerPlayer &player);

    static void tick(ServerNetworkHandler &owner, ServerPlayer &player);
};
