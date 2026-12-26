#pragma once

#include "Core/Math/AxisAlignedBB.h"
#include "Core/Math/Vector3f.h"

#include <cstdint>
#include <vector>

class Actor;
class MobActor;
class ServerActor;
class ServerPlayer;
class ServerNetworkHandler;
struct PushableByEntityPreset;

class ActorPushSystem {
public:
    static AxisAlignedBB boundingBoxOf(const ServerActor &actor);

    static AxisAlignedBB boundingBoxOf(const Actor &actor);

    // where the players see it: not where a player hit with a high ping is yet
    static AxisAlignedBB shownBoxOf(const Actor &actor);

    // a minecraft:pushable_by_entity ball preset adds its kick to the default push
    static Vector3f computePush(ServerNetworkHandler &owner, ServerActor &actor, const Vector3f &motion);

    static void applyAfterMove(ServerNetworkHandler &owner, MobActor &actor);

    static bool hasPlayerPushRequest(const ServerNetworkHandler &owner, const ServerPlayer &player);
    static void applyAfterPlayerMove(ServerNetworkHandler &owner, ServerPlayer &player);

private:
    struct Contact;

    static Vector3f _computePush(ServerNetworkHandler &owner, ServerActor &actor, const Vector3f &offset,
                                 std::vector<Contact> *pendingContacts);

    static void _playKickSound(ServerNetworkHandler &owner, ServerActor &actor, const PushableByEntityPreset &preset,
                               const Vector3f &kick);

    static void _accumulate(const AxisAlignedBB &self, const AxisAlignedBB &other, float &positiveX, float &negativeX,
                            float &positiveZ, float &negativeZ);
};
