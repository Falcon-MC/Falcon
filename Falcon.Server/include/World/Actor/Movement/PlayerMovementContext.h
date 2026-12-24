#pragma once

#include "World/Actor/Movement/MovementPhysics.h"
#include "World/Actor/Movement/PlayerMovementRegistry.h"
#include "World/Level/Block/BlockView.h"

class Level;
class NetworkIdentifier;
class ServerNetworkHandler;
class ServerPlayer;

struct PlayerMovementContext {
    ServerNetworkHandler &owner;
    const NetworkIdentifier &id;
    ServerPlayer &player;
    Level &level;
    // every block is read here, not in the level: the client moves among the ones it shows
    BlockView blocks;
    PlayerMovementRegistry &registry;
    PlayerMovementRegistry::Entity entity;
    SimulatedStateVector &state;
    MoveInputComponent &input;
    MovementAbilitiesComponent &abilities;
    PlayerLiquidContactComponent &contact;
    PlayerPredictionComponent &prediction;
    PlayerTravelComponent &travel;
    PlayerPoseComponent &pose;
    AutoClimbTravelFlagComponent &autoClimb;
    WaterTravelFlagComponent &waterTravel;
    LiquidTravelFlagComponent &liquidTravel;

    PlayerMovementContext(ServerNetworkHandler &owner, const NetworkIdentifier &id, ServerPlayer &player, Level &level,
                          PlayerMovementRegistry &registry, PlayerMovementRegistry::Entity entity)
            : owner(owner), id(id), player(player), level(level), blocks(level, player), registry(registry),
              entity(entity), state(registry.get<SimulatedStateVector>(entity)),
              input(registry.get<MoveInputComponent>(entity)),
              abilities(registry.get<MovementAbilitiesComponent>(entity)),
              contact(registry.get<PlayerLiquidContactComponent>(entity)),
              prediction(registry.get<PlayerPredictionComponent>(entity)),
              travel(registry.get<PlayerTravelComponent>(entity)), pose(registry.get<PlayerPoseComponent>(entity)),
              autoClimb(registry.get<AutoClimbTravelFlagComponent>(entity)),
              waterTravel(registry.get<WaterTravelFlagComponent>(entity)),
              liquidTravel(registry.get<LiquidTravelFlagComponent>(entity)) {}
};
