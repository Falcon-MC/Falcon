#pragma once

class ServerNetworkHandler;
class ServerPlayer;

class GlidingCollisionDamageSystem {
public:
    static float damageOf(float speed, float speedLeft);

    // the sideways speed the glide asked for and what the wall left of it
    static void hitWall(ServerPlayer &player, float speed, float speedLeft);

    static void tick(ServerNetworkHandler &owner, ServerPlayer &player);
};
