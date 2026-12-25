#include "Network/ServerNetworkHandler.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Misc/CushionActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/RideSystem.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

class ServerTickProbe {
public:
    static void leave(ServerNetworkHandler &owner, const NetworkIdentifier &id) {
        owner.onConnectionClosed(id, DisconnectFailReason::Disconnected, "");
    }

    static void resume(ServerNetworkHandler &owner, ServerPlayer &player) {
        owner._resumeRide(player);
    }
};

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    struct Arena {
        ServerNetworkHandler mOwner{"Ride after rejoin", "", 2};
        Level &mLevel = mOwner.getWorlds().getDefault().getOverworld();

        Arena() {
            for (int x = -1; x <= 1; ++x) {
                for (int z = -1; z <= 1; ++z)
                    mLevel.insertChunk(LevelChunk(x, z)).setPopulated(true);
            }
        }

        ServerPlayer &join(const std::string &name, uint64_t session, int64_t uniqueId, float x = 0.5f) {
            const NetworkIdentifier id(name, session);
            ServerPlayer &player = mOwner.getPlayers().try_emplace(id, id, mOwner.allocateRuntimeId()).first->second;
            player.setName(name);
            player.setUniqueId(uniqueId);
            player.getAttributes() = ActorAttributes::createPlayerDefaults();
            player.moveToLevel(mLevel);
            player.setPosition(Vector3f(x, 64.0f, 0.5f));
            player.setLoginState(ServerPlayer::LoginState::Spawned);
            player.getInventoryManager().attach(&player, &mOwner);
            player.waitForRide();
            return player;
        }

        ServerActor &cushion() {
            ServerActor *cushion = mOwner.spawnActor(mLevel, CushionActor::IDENTIFIER, Vector3f(0.5f, 64.0f, 0.5f));
            require(cushion != nullptr, "could not place the cushion");
            return *cushion;
        }

        // sits down, then leaves the server
        void leaveSeated(ServerActor &cushion, uint64_t session, int64_t uniqueId) {
            ServerPlayer &player = join("Rider", session, uniqueId);
            require(RideSystem::mount(mOwner, player, cushion, true), "the player could not sit down");
            ServerTickProbe::leave(mOwner, NetworkIdentifier("Rider", session));
            require(!cushion.hasPassengers(), "a player who left still sits on the cushion");
            require(cushion.getPendingPassengers() == std::vector<int64_t>{uniqueId},
                    "the cushion did not keep the seat of the player who left");
        }
    };

    void seatIsTakenAgain() {
        Arena arena;
        ServerActor &cushion = arena.cushion();
        arena.leaveSeated(cushion, 1, 9001);

        const Tag saved = cushion.saveNbt();
        const Tag *links = saved.get("LinksTag");
        require(links != nullptr && links->isList() && links->getList().size() == 1
                        && links->getList()[0].getLong("entityID") == 9001,
                "the seat was not saved with the cushion");

        ServerPlayer &back = arena.join("Rider", 2, 9001);
        ServerTickProbe::resume(arena.mOwner, back);
        require(!back.isRiding() && back.isWaitingForRide(), "the player sat down before it was shown the cushion");
        back.getVisibleActors().insert(cushion.getRuntimeId());
        ServerTickProbe::resume(arena.mOwner, back);
        require(back.getVehicleId() == cushion.getUniqueId()
                        && cushion.getPassengers() == std::vector<int64_t>{9001},
                "the player did not sit down again");
        require(cushion.getPendingPassengers().empty() && !back.isWaitingForRide(), "the seat stayed reserved");
    }

    void seatIsGivenUp() {
        Arena arena;
        ServerActor &cushion = arena.cushion();
        arena.leaveSeated(cushion, 1, 9001);
        ServerPlayer &other = arena.join("Other", 3, 9002);
        require(RideSystem::mount(arena.mOwner, other, cushion, true), "another player could not take the free seat");

        ServerPlayer &late = arena.join("Rider", 2, 9001);
        late.getVisibleActors().insert(cushion.getRuntimeId());
        ServerTickProbe::resume(arena.mOwner, late);
        require(!late.isRiding() && cushion.getPassengers() == std::vector<int64_t>{9002},
                "a returning player took the seat of another");
        require(cushion.getPendingPassengers().empty(), "a taken seat stayed reserved");
    }

    void farSeatIsGivenUp() {
        Arena arena;
        ServerActor &cushion = arena.cushion();
        arena.leaveSeated(cushion, 1, 9001);
        ServerPlayer &away = arena.join("Rider", 2, 9001, 12.5f);
        away.getVisibleActors().insert(cushion.getRuntimeId());
        ServerTickProbe::resume(arena.mOwner, away);
        require(!away.isRiding() && cushion.getPendingPassengers().empty(),
                "a player back somewhere else was pulled onto the cushion");
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
            / ("falcon-ride-rejoin-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        seatIsTakenAgain();
        seatIsGivenUp();
        farSeatIsGivenUp();
        std::cout << "ride after rejoin checks passed\n";
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
