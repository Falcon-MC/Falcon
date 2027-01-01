#pragma once

class ServerNetworkHandler;
class ServerPlayer;

// what default-player-permission-level lets a player who is not an operator do
class PlayerAccess {
public:
    // a visitor looks at the world: no building, no mining, no doors, switches or containers, no attack, no
    // shot or throw
    static bool isVisitor(const ServerNetworkHandler &owner, const ServerPlayer &player);

    // an operator the protected spawn does not hold off
    static bool ignoresSpawnProtection(const ServerNetworkHandler &owner, const ServerPlayer &player);
};
