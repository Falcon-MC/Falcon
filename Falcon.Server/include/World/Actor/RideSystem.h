#pragma once

#include "Core/Math/Vector3f.h"
#include "Protocol/Types/EntityLinkData.h"

#include <cstddef>
#include <cstdint>
#include <vector>

class Actor;
class EntityDataMap;
class ServerActor;
class ServerNetworkHandler;

class RideSystem {
public:
    static bool mount(ServerNetworkHandler &owner, Actor &rider, ServerActor &vehicle, bool riderInitiated);

    static void dismount(ServerNetworkHandler &owner, Actor &rider, bool riderInitiated);

    static void ejectAll(ServerNetworkHandler &owner, Actor &vehicle);

    static void appendLinks(const Actor &actor, std::vector<EntityLinkData> &links);

    static Actor *resolve(ServerNetworkHandler &owner, int64_t uniqueId);

    static bool carriesPlayer(ServerNetworkHandler &owner, const Actor &vehicle);

    // what a passenger's actor data says of its seat: the place, how far it may turn, and the camera
    static void appendSeatData(ServerNetworkHandler &owner, const Actor &passenger, EntityDataMap &metadata);

    // SEAT_POSITION: the vehicle seat raised by the passenger's height offset
    static Vector3f syncedSeatOf(const Actor &vehicle, const Actor &passenger, size_t index, size_t passengerCount);

    // a mob against a vehicle that pulls mobs in: one that just got out of it has to stop touching it first
    static bool climbsIn(Actor &mob, const Actor &vehicle, bool touches);

    static void syncPassengerPositions(ServerNetworkHandler &owner, Actor &vehicle);
};
