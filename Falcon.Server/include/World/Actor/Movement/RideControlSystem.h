#pragma once

#include "World/Actor/Movement/RideControlState.h"

class MobActor;
class PlayerAuthInputPacket;
class ServerNetworkHandler;
class ServerPlayer;

enum class RideControlType { None, Ground, Air, Water, Item };

class RideControlSystem {
public:
    static RideControlType controlTypeOf(const MobActor &mob);

    static bool isControlledBy(const MobActor &mob, const ServerPlayer &player);

    static ServerPlayer *controllerOf(ServerNetworkHandler &owner, const MobActor &mob);

    static void receiveInput(ServerNetworkHandler &owner, ServerPlayer &player, const PlayerAuthInputPacket &packet);

    static bool tick(ServerNetworkHandler &owner, MobActor &mob);

    // Check the current controller and mount before consuming an admitted player packet.
    static MobActor *catchupMount(ServerNetworkHandler &owner, const ServerPlayer &player);

    // Advance one already staged control input and place the passengers after travel.
    static bool tickMovementCatchup(ServerNetworkHandler &owner, MobActor &mob, const ServerPlayer &expectedRider);

    static bool tryBoost(ServerNetworkHandler &owner, ServerPlayer &player);

    static void syncFlags(ServerNetworkHandler &owner, MobActor &mob);

    static void reset(MobActor &mob);

private:
    friend class RideControlProbe;

    static void _applyInput(ServerNetworkHandler &owner, MobActor &mob, RideControlType type);

    static bool _holdsControlItem(const MobActor &mob, const ServerPlayer &player);

    static bool _handleJumpOrDash(ServerNetworkHandler &owner, MobActor &mob, RideControlType type);

    static bool _tryDash(ServerNetworkHandler &owner, MobActor &mob, RideControlType type, float charge);

    static void _tickGround(ServerNetworkHandler &owner, MobActor &mob);

    static void _tickAir(MobActor &mob);

    static void _tickWater(ServerNetworkHandler &owner, MobActor &mob);

    static void _tickItem(MobActor &mob);

    static void _tickCooldowns(ServerNetworkHandler &owner, MobActor &mob);

    static void _applyAirRotation(MobActor &mob, float targetYaw);

    static void _applySlipperyImpulse(MobActor &mob, float wishX, float wishZ, float strength, float cap,
                                      float controlScale, float slipperiness);

    static void _applySlipperyLookInput(MobActor &mob, float wishX, float wishZ, float strength, float cap,
                                        float slipperiness);
};
