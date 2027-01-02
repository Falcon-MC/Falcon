#include "Network/Handler/MovementHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/SetActorDataPacket.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/RideSystem.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    struct Received {
        std::optional<int16_t> air;
        std::optional<bool> breathing;
        size_t entries = 0;
    };

    class Pool {
    public:
        Pool() {
            level.setOwner(&owner);
            level.insertChunk(LevelChunk(0, 0)).setPopulated(true);
            for (ServerPlayer *player: {&diver, &viewer}) {
                player->getAttributes() = ActorAttributes::createPlayerDefaults();
                player->moveToLevel(level);
                player->setPosition(Vector3f(8.5f, 100.0f, 8.5f));
                player->setLoginState(ServerPlayer::LoginState::Spawned);
                player->getInventoryManager().attach(player, &owner);
            }
            owner.getNetworkHandler().setOutboundFilter([this](const NetworkIdentifier &id, std::string &bytes) {
                record(id, bytes);
                return false;
            });
            // the first tick settles the flags the diver was created with
            tick(false);
        }

        ~Pool() {
            owner.getNetworkHandler().setOutboundFilter(nullptr);
        }

        void tick(bool eyeInWater) {
            own.clear();
            seen.clear();
            MovementHandler::tickBreathing(owner, diver, eyeInWater);
        }

        void requireOwnAirOnly(const char *message) const {
            require(own.size() == 1 && own[0].entries == 1 && own[0].air == diver.getAirSupply(), message);
        }

        void requireBreathing(bool breathing, const char *message) const {
            require(own.size() == 1 && own[0].breathing == breathing && own[0].air == diver.getAirSupply(), message);
            require(seen.size() == 1 && seen[0].breathing == breathing, message);
        }

        ServerNetworkHandler owner{"Breathing", "", 2};
        Level &level = owner.getWorlds().getDefault().getOverworld();
        const NetworkIdentifier diverId{"diver", 100};
        const NetworkIdentifier viewerId{"viewer", 101};
        ServerPlayer &diver = owner.getPlayers().try_emplace(diverId, diverId, 100).first->second;
        ServerPlayer &viewer = owner.getPlayers().try_emplace(viewerId, viewerId, 101).first->second;
        std::vector<Received> own;
        std::vector<Received> seen;

    private:
        void record(const NetworkIdentifier &id, const std::string &bytes) {
            ReadOnlyBinaryStream header(bytes);
            unsigned char sender = 0, recipient = 0;
            if (Packet::peekId(header, sender, recipient) != MinecraftPacketIds::SetActorData)
                return;

            ReadOnlyBinaryStream body(bytes);
            SetActorDataPacket packet;
            packet.readHeader(body);
            packet.read(body, owner.getCodecContext());
            if (packet.mRuntimeActorId != (int64_t) diver.getRuntimeId())
                return;

            Received received;
            received.entries = packet.mMetadata.mEntries.size();
            for (const EntityDataEntry &entry: packet.mMetadata.mEntries) {
                if (entry.mId == ActorFlags::AIR_SUPPLY_DATA_ID)
                    received.air = entry.mShortValue;
                else if (entry.mId == ActorFlags::FLAGS_DATA_ID)
                    received.breathing = ((uint64_t) entry.mLongValue >> (int) ActorFlag::Breathing & 1) != 0;
            }
            (id == diverId ? own : seen).push_back(received);
        }
    };

    void checkDive() {
        Pool pool;
        pool.tick(true);
        pool.requireBreathing(false, "the start of a dive did not reach the diver and the viewer");

        for (int tick = 0; tick < 5; ++tick) {
            const int before = pool.diver.getAirSupply();
            pool.tick(true);
            require(pool.diver.getAirSupply() == before - 1, "a tick under water did not cost one air");
            pool.requireOwnAirOnly("the diver did not get the air it lost");
            require(pool.seen.empty(), "the viewer got the air of the diver");
        }

        pool.diver.setAirSupply(ServerPlayer::MAX_AIR_SUPPLY - 12);
        pool.tick(false);
        pool.requireBreathing(true, "the end of a dive did not reach the diver and the viewer");
        for (int tick = 0; tick < 2; ++tick) {
            pool.tick(false);
            pool.requireOwnAirOnly("the diver did not get the air it took back");
            require(pool.seen.empty(), "the viewer got the air the diver took back");
        }
        require(pool.diver.getAirSupply() == ServerPlayer::MAX_AIR_SUPPLY, "the air was not refilled");
        pool.tick(false);
        require(pool.own.empty() && pool.seen.empty(), "a full air supply was sent again");
    }

    void checkDrowning() {
        Pool pool;
        pool.tick(true);
        pool.diver.setAirSupply(-19);
        const float health = pool.diver.getHealth();
        pool.tick(true);
        require(pool.diver.getHealth() < health, "a player out of air did not drown");
        require(!pool.own.empty() && pool.own.back().air == 0, "the diver did not get the air a drowning hit resets");
    }

    void checkTurtleHelmet() {
        Pool pool;
        pool.diver.getInventory().setArmor(PlayerInventory::ARMOR_HEAD,
                                           pool.owner.createItemStack("minecraft:turtle_helmet", 1));
        pool.tick(false);
        for (int tick = 0; tick < 200; ++tick) {
            pool.tick(true);
            require(pool.diver.getFlags().get(ActorFlag::Breathing), "the turtle helmet ran out too early");
            require(pool.seen.empty(), "the viewer got data while the turtle helmet held");
        }
        pool.tick(true);
        pool.requireBreathing(false, "the end of the turtle helmet did not reach the diver and the viewer");
    }

    void checkNautilus() {
        Pool pool;
        auto *nautilus = dynamic_cast<MobActor *>(
                pool.owner.spawnActor(pool.level, "minecraft:nautilus", Vector3f(8.5f, 100.0f, 8.5f)));
        require(nautilus != nullptr, "the nautilus did not spawn");
        nautilus->addComponentGroup("minecraft:nautilus_tame_saddled_in_water");
        require(nautilus->getComponent("minecraft:underwater_mount_breathing") != nullptr,
                "a saddled nautilus does not hold the air of its rider");
        pool.tick(true);
        pool.tick(true);
        require(RideSystem::mount(pool.owner, pool.diver, *nautilus, true), "the nautilus was not mounted");

        const int air = pool.diver.getAirSupply();
        pool.tick(true);
        pool.requireBreathing(true, "the breath of a nautilus did not reach the diver and the viewer");
        pool.tick(true);
        require(pool.diver.getAirSupply() == air && pool.own.empty() && pool.seen.empty(),
                "the air of a nautilus rider did not stand still");
    }

    // a flag changed without a packet of its own still goes out with the air
    void checkPendingFlags() {
        Pool pool;
        pool.tick(true);
        pool.diver.getFlags().set(ActorFlag::Riding, true);
        pool.tick(true);
        pool.requireBreathing(false, "a pending flag did not reach the diver and the viewer");
        pool.tick(true);
        pool.requireOwnAirOnly("the flags were sent again with the air");
        require(pool.seen.empty(), "the viewer got the air after a pending flag");
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-breathing-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        EntityDefinitions::initialize();
        checkDive();
        checkDrowning();
        checkTurtleHelmet();
        checkNautilus();
        checkPendingFlags();
    } catch (const std::exception &error) {
        std::clog << "Breathing regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
