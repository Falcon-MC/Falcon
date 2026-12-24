#pragma once

class Actor;
class ServerNetworkHandler;
struct LiquidContact;

class LiquidSplashSystem {
public:
    // a player or a mob, before its move; contact: the liquids around it; height: of its box
    static void tick(ServerNetworkHandler &owner, Actor &actor, const LiquidContact &contact, float height);
};
