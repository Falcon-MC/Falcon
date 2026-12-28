#pragma once

#include "Core/Math/Vector3f.h"
#include "World/Actor/Movement/PhysicsComponent.h"
#include "World/Actor/Movement/RideControlState.h"

#include <cstdint>

class Level;
class MobActor;
class PlayerAuthInputPacket;
class ServerNetworkHandler;
class ServerPlayer;
struct MobTravel;
struct VehicleInputIntentComponent;

enum class RideControlType { None, Ground, Air, Water, Item };

// a mount goes by its rider: it only says what the shared travel of mobs is asked for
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

    // the physics of the travel, with what a rider in control changes to them
    static PhysicsComponent physicsOf(const MobActor &mob);

    // the charged jump or dash, given from the ground (a dash in water too)
    static void releaseJump(Level &level, MobActor &mob, const MobTravel &travel, Vector3f &motion);

    // back on the ground: a jump still waiting is lost, and a horse stops rearing
    static void land(MobActor &mob);

    // on its hind legs for a second
    static void rear(MobActor &mob);

    static void stopRearing(MobActor &mob);

    static bool tryBoost(ServerNetworkHandler &owner, ServerPlayer &player, bool *started = nullptr);

    static void syncFlags(ServerNetworkHandler &owner, MobActor &mob);

    static void reset(MobActor &mob);

private:
    friend class RideControlProbe;

    static void _tickTimers(ServerNetworkHandler &owner, MobActor &mob);

    static ServerPlayer *_itemController(ServerNetworkHandler &owner, const MobActor &mob);

    static bool _holdsControlItem(const MobActor &mob, const ServerPlayer &player);

    static void _applyIntent(ServerNetworkHandler &owner, MobActor &mob, ServerPlayer &rider, RideControlType type);

    static void _chargeJump(ServerNetworkHandler &owner, MobActor &mob, ServerPlayer &rider, bool held);

    static void _askJump(ServerNetworkHandler &owner, MobActor &mob, int32_t charge);

    static void _turn(MobActor &mob, const VehicleInputIntentComponent &intent);

    static Vector3f _groundIntent(const MobActor &mob, const VehicleInputIntentComponent &intent);

    static Vector3f _cameraIntent(const MobActor &mob, const VehicleInputIntentComponent &intent);

    static float _groundSpeed(const MobActor &mob, const VehicleInputIntentComponent &intent);

    static void _dash(MobActor &mob, float scale, float lift, Vector3f &motion);

    // minecraft:behavior.controlled_by_player: a pig or a strider goes where its rider looks
    static void _followRider(ServerNetworkHandler &owner, MobActor &mob, const ServerPlayer &rider);

    static bool _isBlockedAhead(Level &level, const MobActor &mob, float reach, float stepHeight);
};
