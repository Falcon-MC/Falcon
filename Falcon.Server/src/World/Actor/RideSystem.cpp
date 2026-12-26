#include "World/Actor/RideSystem.h"

#include "World/Actor/ActorFlags.h"
#include "World/Actor/Component/ActorKindComponents.h"
#include "World/Actor/Component/RidingPrevIDComponent.h"
#include "World/Actor/Definition/Molang.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/ServerActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/Movement/PlayerMovementSimulator.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Level/Level.h"
#include "World/Level/Vibration/GameEvent.h"
#include "Core/Math/VectorMath.h"
#include "Core/Event/EventBus.h"
#include "Protocol/Packets/SetActorDataPacket.h"
#include "Protocol/Packets/SetActorLinkPacket.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <algorithm>
#include <cmath>

namespace {
    constexpr int32_t SEAT_POSITION = 56;
    constexpr int32_t SEAT_LIMITS_ROTATION = 57;
    constexpr int32_t SEAT_ROTATION_LIMIT = 58;
    constexpr int32_t SEAT_IS_TURNED = 59;
    constexpr int32_t SEAT_ROTATION = 60;
    constexpr int32_t SEAT_CAMERA_RADIUS = 134;
    constexpr int32_t SEAT_CAMERA_SMOOTHING = 135;
    constexpr float DEGREES_TO_RADIANS = 0.017453292519943295f;
    // a player sits this much lower than it stands, as humanoid mobs do with a height of their own
    constexpr float PLAYER_RIDING_HEIGHT = -0.4f;
    // past half a turn: no limit
    constexpr float NO_ROTATION_LIMIT = 181.0f;

    EntityLinkType linkTypeFor(const Actor &vehicle, int64_t passengerId) {
        const std::vector<int64_t> &passengers = vehicle.getPassengers();
        if (!passengers.empty() && passengers.front() == passengerId)
            return EntityLinkType::Rider;

        return EntityLinkType::Passenger;
    }

    EntityLinkData makeLink(int64_t vehicleId, int64_t passengerId, EntityLinkType type, bool riderInitiated) {
        EntityLinkData link;
        link.mFrom = vehicleId;
        link.mTo = passengerId;
        link.mType = type;
        link.mImmediate = true;
        link.mRiderInitiated = riderInitiated;
        link.mVehicleAngularVelocity = 0.0f;
        return link;
    }

    void sendToWatchers(ServerNetworkHandler &owner, const Actor &vehicle, const Actor &passenger,
                        const Packet &packet) {
        for (auto &entry: owner.getPlayers()) {
            ServerPlayer &player = entry.second;
            if (!player.isSpawned())
                continue;

            const bool watches = player.getUniqueId() == passenger.getUniqueId()
                                 || owner.canPlayerSeeActor(player, vehicle)
                                 || owner.canPlayerSeeActor(player, passenger);
            if (!watches)
                continue;

            owner.getNetworkHandler().send(player.getNetworkIdentifier(), packet, owner.getCodecContext());
        }
    }

    void appendByte(EntityDataMap &metadata, int32_t id, bool value) {
        EntityDataEntry entry;
        entry.mId = id;
        entry.mFormat = EntityDataFormat::Byte;
        entry.mByteValue = value ? 1 : 0;
        metadata.mEntries.push_back(entry);
    }

    void appendFloat(EntityDataMap &metadata, int32_t id, float value) {
        EntityDataEntry entry;
        entry.mId = id;
        entry.mFormat = EntityDataFormat::Float;
        entry.mFloatValue = value;
        metadata.mEntries.push_back(entry);
    }

    const EntityDefinitions::Rideable::Seat *seatOf(const Actor &vehicle, size_t index, size_t passengerCount) {
        const ServerActor *actor = dynamic_cast<const ServerActor *>(&vehicle);
        return actor == nullptr ? nullptr : actor->getSeat(index, passengerCount);
    }

    float rotationOf(const EntityDefinitions::Rideable::Seat &seat, const Actor &passenger) {
        if (!seat.mRotationExpression.empty())
            return (float) Molang::evaluate(seat.mRotationExpression, passenger).mNumber;
        return seat.mRotation.value_or(0.0f);
    }

    void fillSeatData(const Actor &vehicle, const Actor &passenger, size_t index, size_t passengerCount,
                      EntityDataMap &metadata) {
        EntityDataEntry position;
        position.mId = SEAT_POSITION;
        position.mFormat = EntityDataFormat::Vector3f;
        position.mVector3fValue = RideSystem::syncedSeatOf(vehicle, passenger, index, passengerCount);
        metadata.mEntries.push_back(position);

        // a seat without these says so: the one before may have had them
        const auto *seat = seatOf(vehicle, index, passengerCount);
        const bool turned = seat != nullptr && (seat->mRotation || !seat->mRotationExpression.empty());
        const float limit = seat == nullptr ? NO_ROTATION_LIMIT : seat->mRotationLimit.value_or(NO_ROTATION_LIMIT);
        appendByte(metadata, SEAT_LIMITS_ROTATION, seat != nullptr && seat->mRotationLimit.has_value());
        appendFloat(metadata, SEAT_ROTATION_LIMIT, limit);
        appendByte(metadata, SEAT_IS_TURNED, turned);
        appendFloat(metadata, SEAT_ROTATION, turned ? rotationOf(*seat, passenger) : 0.0f);
        appendFloat(metadata, SEAT_CAMERA_RADIUS, seat == nullptr ? 0.0f : seat->mCameraRadius.value_or(0.0f));
        appendFloat(metadata, SEAT_CAMERA_SMOOTHING, seat == nullptr ? 0.0f : seat->mCameraSmoothing.value_or(0.0f));
    }

    size_t passengerIndexOf(const Actor &vehicle, int64_t passengerId) {
        const std::vector<int64_t> &passengers = vehicle.getPassengers();
        for (size_t index = 0; index < passengers.size(); ++index) {
            if (passengers[index] == passengerId)
                return index;
        }
        return passengers.size();
    }

    Vector3f seatOffsetOf(const Actor &vehicle, size_t index, size_t passengerCount) {
        const ServerActor *actor = dynamic_cast<const ServerActor *>(&vehicle);
        if (actor == nullptr)
            return Vector3f(0.0f, 0.0f, 0.0f);

        return actor->getSeatOffset(index, passengerCount);
    }

    // vanilla writes the passenger's height offset into the synced seat: the client puts the passenger's network
    // position (eyes for a player) there; our positions are feet based: the server side keeps the bare seat
    float heightOffsetOf(const Actor &passenger) {
        if (dynamic_cast<const ServerPlayer *>(&passenger) != nullptr)
            return PlayerMovementSimulator::PLAYER_BASE_OFFSET + PLAYER_RIDING_HEIGHT;

        if (const MobActor *mob = dynamic_cast<const MobActor *>(&passenger))
            return mob->getFlags().get(ActorFlag::Baby) ? 0.0f : mob->getAdultRidingHeight();

        const ServerActor *actor = dynamic_cast<const ServerActor *>(&passenger);
        return actor == nullptr ? 0.0f : actor->getBaseOffset();
    }

    // positions are feet based here: a player's own offset only goes into the data the client reads
    Vector3f feetSeatOf(const Actor &vehicle, const Actor &passenger, size_t index, size_t passengerCount) {
        return dynamic_cast<const MobActor *>(&passenger) == nullptr
                       ? seatOffsetOf(vehicle, index, passengerCount)
                       : RideSystem::syncedSeatOf(vehicle, passenger, index, passengerCount);
    }

    // on a seat that limits how far it turns, a mob faces where the seat does and only its head moves
    void faceSeat(const Actor &vehicle, Actor &passenger, const EntityDefinitions::Rideable::Seat &seat) {
        const float front = VectorMath::wrapDegrees(vehicle.getRotation().y + rotationOf(seat, passenger));
        const float limit = *seat.mRotationLimit;
        const Vector3f rotation = passenger.getRotation();
        const float head = VectorMath::wrapDegrees(rotation.z - front);
        passenger.setRotation(Vector3f(rotation.x, front, front + std::max(-limit, std::min(limit, head))));
    }

    Vector3f seatPositionOf(const Actor &vehicle, const Vector3f &seat) {
        const float yaw = vehicle.getRotation().y * DEGREES_TO_RADIANS;
        const float cosine = std::cos(yaw);
        const float sine = std::sin(yaw);
        const ServerActor *actor = dynamic_cast<const ServerActor *>(&vehicle);
        const Vector3f position = actor == nullptr ? vehicle.getPosition() : actor->getNetworkPosition();
        return Vector3f(position.x + seat.x * cosine - seat.z * sine, position.y + seat.y,
                        position.z + seat.x * sine + seat.z * cosine);
    }

    void refreshSeats(ServerNetworkHandler &owner, Actor &vehicle) {
        const std::vector<int64_t> passengers = vehicle.getPassengers();
        for (size_t index = 0; index < passengers.size(); ++index) {
            Actor *passenger = RideSystem::resolve(owner, passengers[index]);
            if (passenger == nullptr)
                continue;

            SetActorDataPacket packet;
            packet.mRuntimeActorId = (int64_t) passenger->getRuntimeId();
            fillSeatData(vehicle, *passenger, index, passengers.size(), packet.mMetadata);
            sendToWatchers(owner, vehicle, *passenger, packet);
        }
    }
}

void RideSystem::appendSeatData(ServerNetworkHandler &owner, const Actor &passenger, EntityDataMap &metadata) {
    const Actor *vehicle = resolve(owner, passenger.getVehicleId());
    if (vehicle == nullptr)
        return;

    const size_t count = vehicle->getPassengers().size();
    const size_t index = passengerIndexOf(*vehicle, passenger.getUniqueId());
    if (index < count)
        fillSeatData(*vehicle, passenger, index, count, metadata);
}

Vector3f RideSystem::syncedSeatOf(const Actor &vehicle, const Actor &passenger, size_t index, size_t passengerCount) {
    Vector3f seat = seatOffsetOf(vehicle, index, passengerCount);
    seat.y += heightOffsetOf(passenger);
    return seat;
}

bool RideSystem::mount(ServerNetworkHandler &owner, Actor &rider, ServerActor &vehicle, bool riderInitiated) {
    if (rider.getUniqueId() == vehicle.getUniqueId())
        return false;

    for (Actor *above = resolve(owner, vehicle.getVehicleId()); above != nullptr;
         above = resolve(owner, above->getVehicleId())) {
        if (above->getUniqueId() == rider.getUniqueId())
            return false;
    }

    EventSignal<ActorMountBeforeEvent> &mounting = owner.getEventBus().before().mActorMount;
    if (mounting.hasSubscribers()) {
        ActorMountBeforeEvent event(rider, vehicle);
        mounting.emit(event);
        if (event.isCancelled())
            return false;
    }

    if (rider.isRiding())
        dismount(owner, rider, riderInitiated);

    vehicle._addPassenger(rider.getUniqueId());
    rider._setVehicleId(vehicle.getUniqueId());
    rider.getFlags().set(ActorFlag::Riding, true);

    const size_t count = vehicle.getPassengers().size();
    rider.setPosition(seatPositionOf(vehicle, feetSeatOf(vehicle, rider, count - 1, count)));

    SetActorLinkPacket packet;
    packet.mActorLink = makeLink(vehicle.getUniqueId(), rider.getUniqueId(), linkTypeFor(vehicle, rider.getUniqueId()),
                                 riderInitiated);
    sendToWatchers(owner, vehicle, rider, packet);
    refreshSeats(owner, vehicle);

    vehicle.onPassengerAdded(owner, rider);
    owner.getLevelFor(rider).postGameEvent(GameEvents::ENTITY_MOUNT, rider.getPosition(), &rider);
    return true;
}

void RideSystem::dismount(ServerNetworkHandler &owner, Actor &rider, bool riderInitiated) {
    Actor *vehicle = resolve(owner, rider.getVehicleId());
    EventSignal<ActorDismountBeforeEvent> &dismounting = owner.getEventBus().before().mActorDismount;
    if (dismounting.hasSubscribers() && vehicle != nullptr) {
        ActorDismountBeforeEvent event(rider, *vehicle);
        dismounting.emit(event);
        // a handler may have mounted the rider elsewhere or removed the vehicle
        vehicle = resolve(owner, rider.getVehicleId());
    }

    rider._setVehicleId(0);
    rider.getFlags().set(ActorFlag::Riding, false);

    if (vehicle == nullptr)
        return;

    const size_t index = passengerIndexOf(*vehicle, rider.getUniqueId());
    const size_t count = vehicle->getPassengers().size();
    ServerActor *serverVehicle = dynamic_cast<ServerActor *>(vehicle);
    const Vector3f standing = serverVehicle != nullptr ? serverVehicle->getDismountPosition(index, count)
                                                       : seatPositionOf(*vehicle, seatOffsetOf(*vehicle, index, count));

    vehicle->_removePassenger(rider.getUniqueId());
    if (const auto entity = rider.getLevelEntity(); entity && rider.hasKind<MobFlagComponent>())
        entity.emplace_or_replace<RidingPrevIDComponent>(vehicle->getUniqueId());

    SetActorLinkPacket packet;
    packet.mActorLink = makeLink(vehicle->getUniqueId(), rider.getUniqueId(), EntityLinkType::Remove, riderInitiated);
    sendToWatchers(owner, *vehicle, rider, packet);
    refreshSeats(owner, *vehicle);

    ServerPlayer *playerRider = dynamic_cast<ServerPlayer *>(&rider);
    if (playerRider == nullptr) {
        rider.teleport(standing);
    } else if (riderInitiated && !owner.getProperties().getServerAuthoritativeDismountStrict()
               && !vehicle->getFlags().get(ActorFlag::DoesServerAuthOnlyDismount)) {
        playerRider->getMovementValidator().allowDismountPosition();
    } else {
        playerRider->teleport(owner, standing);
    }

    if (serverVehicle != nullptr)
        serverVehicle->onPassengerRemoved(owner, rider);
    owner.getLevelFor(rider).postGameEvent(GameEvents::ENTITY_DISMOUNT, rider.getPosition(), &rider);
}

void RideSystem::ejectAll(ServerNetworkHandler &owner, Actor &vehicle) {
    const std::vector<int64_t> passengers = vehicle.getPassengers();
    for (const int64_t passengerId: passengers) {
        Actor *passenger = resolve(owner, passengerId);
        if (passenger != nullptr)
            dismount(owner, *passenger, false);
    }

    vehicle._clearPassengers();
}

void RideSystem::appendLinks(const Actor &actor, std::vector<EntityLinkData> &links) {
    for (const int64_t passengerId: actor.getPassengers())
        links.push_back(makeLink(actor.getUniqueId(), passengerId, linkTypeFor(actor, passengerId), false));
}

bool RideSystem::carriesPlayer(ServerNetworkHandler &owner, const Actor &vehicle) {
    const std::vector<int64_t> &passengers = vehicle.getPassengers();
    return std::any_of(passengers.begin(), passengers.end(), [&](int64_t id) {
        const Actor *passenger = resolve(owner, id);
        return passenger != nullptr && passenger->isPlayer();
    });
}

Actor *RideSystem::resolve(ServerNetworkHandler &owner, int64_t uniqueId) {
    if (uniqueId == 0)
        return nullptr;

    for (auto &entry: owner.getPlayers()) {
        if (entry.second.getUniqueId() == uniqueId)
            return &entry.second;
    }

    return owner.getActor(uniqueId);
}

bool RideSystem::climbsIn(Actor &mob, const Actor &vehicle, bool touches) {
    const auto entity = mob.getLevelEntity();
    const auto *left = entity ? entity.try_get<RidingPrevIDComponent>() : nullptr;
    if (left == nullptr || left->mVehicleId != vehicle.getUniqueId())
        return touches;
    if (!touches)
        entity.remove<RidingPrevIDComponent>();
    return false;
}

void RideSystem::syncPassengerPositions(ServerNetworkHandler &owner, Actor &vehicle) {
    if (!vehicle.hasPassengers())
        return;

    const std::vector<int64_t> &passengers = vehicle.getPassengers();

    for (size_t index = 0; index < passengers.size(); ++index) {
        Actor *passenger = resolve(owner, passengers[index]);
        if (passenger == nullptr)
            continue;

        passenger->setPosition(seatPositionOf(vehicle, feetSeatOf(vehicle, *passenger, index, passengers.size())));
        const auto *seat = seatOf(vehicle, index, passengers.size());
        if (seat != nullptr && seat->mRotationLimit && passenger->hasKind<MobFlagComponent>())
            faceSeat(vehicle, *passenger, *seat);
    }
}
