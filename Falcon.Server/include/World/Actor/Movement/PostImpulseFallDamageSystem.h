#pragma once

#include <optional>

class ServerNetworkHandler;
class ServerPlayer;

// a wind burst or a mace smash that spares the fall: it counts from where the player was then
class PostImpulseFallDamageSystem {
public:
    static void start(ServerPlayer &player);

    // from here too, unless one that still counts started lower
    static void startAtLowest(ServerPlayer &player);

    static void stop(ServerPlayer &player);

    static std::optional<float> startHeight(const ServerPlayer &player);

    // what is left of the fall for a landing here
    static float fallDistance(const ServerPlayer &player);

    static void tick(ServerNetworkHandler &owner, ServerPlayer &player);
};
