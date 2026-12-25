#include "Network/ServerNetworkHandler.h"
#include "Server/PropertiesSettings.h"
#include "Server/ServerPaths.h"
#include "World/Actor/AI/Goal/SwellGoal.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Mob/Hostile/CreeperActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

class ServerTickProbe {
public:
    static void advance(ServerNetworkHandler &owner, int64_t ticks) {
        owner.mCurrentTick += ticks;
    }
};

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    const char *const EXPLODE = "minecraft:explode";

    struct Arena {
        ServerNetworkHandler mOwner{"Creepers", "", 1};
        Level *mLevel = nullptr;
        ServerPlayer *mPlayer = nullptr;

        explicit Arena(const std::filesystem::path &directory) {
            const std::filesystem::path path = directory / "creepers.properties";
            std::ofstream(path) << "difficulty=normal\n";
            mOwner.setProperties(PropertiesSettings(path.string()));
            mLevel = &mOwner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
            for (int32_t x = -1; x <= 1; x++) {
                for (int32_t z = -1; z <= 1; z++) {
                    mLevel->dropChunk(x, z);
                    mLevel->insertChunk(LevelChunk(x, z)).setPopulated(true);
                }
            }
            for (int32_t x = -16; x < 32; x++) {
                for (int32_t z = -16; z < 32; z++)
                    mLevel->setBlockState(x, 99, z, BlockState("minecraft:stone"));
            }

            const NetworkIdentifier id("creeper-target", 9101);
            mPlayer = &mOwner.getPlayers().try_emplace(id, id, 9101).first->second;
            mPlayer->getAttributes() = ActorAttributes::createPlayerDefaults();
            mPlayer->moveToLevel(*mLevel);
            mPlayer->setLoginState(ServerPlayer::LoginState::Spawned);
            mPlayer->getInventoryManager().attach(mPlayer, &mOwner);
        }

        CreeperActor &spawnCreeper(const Vector3f &position) {
            auto *creeper = dynamic_cast<CreeperActor *>(mOwner.spawnActor(*mLevel, CreeperActor::IDENTIFIER, position));
            require(creeper != nullptr, "the creeper did not spawn");
            return *creeper;
        }

        // the player's feet: a creeper's box and the player's are 0.6 wide, so the gap is the distance less 0.6
        void placePlayer(float x, float z = 0.5f) {
            mPlayer->setPosition(Vector3f(x, 100.0f, z));
        }

        bool alive(int64_t uniqueId) {
            return mOwner.getActor(uniqueId) != nullptr;
        }

        void tick(CreeperActor *creeper, int64_t uniqueId) {
            ServerTickProbe::advance(mOwner, 1);
            mLevel->tickTime();
            // the target stays the player: the test is about the fuse, not about choosing a target
            if (creeper != nullptr && alive(uniqueId))
                creeper->setTarget(mOwner, mPlayer->getRuntimeId());
            mOwner.tickActors();
        }
    };

    void litNearItsTargetAndExplodesAfterTheFuse(const std::filesystem::path &directory) {
        Arena arena(directory);
        CreeperActor &creeper = arena.spawnCreeper(Vector3f(0.5f, 100.0f, 0.5f));
        const int64_t id = creeper.getUniqueId();
        // a 1.5 block gap between the boxes: inside the sensor's 2.5
        arena.placePlayer(2.6f);

        arena.tick(&creeper, id);
        require(creeper.getComponent(EXPLODE) != nullptr && creeper.getFlags().get(ActorFlag::Ignited),
                "the creeper did not light its fuse beside its target");
        require(creeper.getSwellDirection() > 0 && creeper.getSwell() == 1, "the lit creeper did not swell");

        int32_t ticks = 1;
        while (arena.alive(id) && ticks < 40) {
            arena.tick(&creeper, id);
            ++ticks;
        }
        require(!arena.alive(id), "the lit creeper never exploded");
        // the definition's fuse_length 1.5: 30 ticks after it was lit
        require(ticks == 31, "the creeper exploded " + std::to_string(ticks) + " ticks after it was lit, not 31");
    }

    void backingOffKeepsTheFuseUntilTheOutsideRange(const std::filesystem::path &directory) {
        {
            Arena arena(directory);
            CreeperActor &creeper = arena.spawnCreeper(Vector3f(0.5f, 100.0f, 0.5f));
            const int64_t id = creeper.getUniqueId();
            arena.placePlayer(2.6f);
            arena.tick(&creeper, id);
            require(creeper.getComponent(EXPLODE) != nullptr, "the creeper did not light its fuse");

            // a 4 block gap: past the inside range, within the outside range of 6, still in sight
            arena.placePlayer(5.1f);
            for (int32_t tick = 0; tick < 5; tick++)
                arena.tick(&creeper, id);
            require(arena.alive(id) && creeper.getComponent(EXPLODE) != nullptr
                            && creeper.getFlags().get(ActorFlag::Ignited),
                    "stepping back within the outside range put the fuse out");
        }
        {
            Arena arena(directory);
            CreeperActor &creeper = arena.spawnCreeper(Vector3f(0.5f, 100.0f, 0.5f));
            const int64_t id = creeper.getUniqueId();
            arena.placePlayer(2.6f);
            arena.tick(&creeper, id);
            for (int32_t tick = 0; tick < 10; tick++)
                arena.tick(&creeper, id);
            const int32_t swollen = creeper.getSwell();

            // a 7 block gap: past the outside range of 6
            arena.placePlayer(8.1f);
            arena.tick(&creeper, id);
            require(creeper.getComponent(EXPLODE) == nullptr && !creeper.getFlags().get(ActorFlag::Ignited),
                    "leaving the outside range did not put the fuse out");
            require(creeper.getSwellDirection() < 0 && creeper.getSwell() == swollen - 1,
                    "the creeper did not start shrinking once its fuse was out");
            // the creeper walks back towards its target meanwhile, still too far to light a fuse
            for (int32_t tick = 0; tick < 5; tick++)
                arena.tick(&creeper, id);
            require(arena.alive(id) && creeper.getComponent(EXPLODE) == nullptr && creeper.getSwell() == swollen - 6,
                    "the creeper exploded or did not keep shrinking after its fuse went out");

            // coming back close lights a fresh fuse, which burns its full length
            arena.placePlayer(creeper.getPosition().x + 2.1f, creeper.getPosition().z);
            int32_t ticks = 0;
            while (arena.alive(id) && ticks < 40) {
                arena.tick(&creeper, id);
                ++ticks;
            }
            require(!arena.alive(id) && ticks == 31,
                    "a relit fuse did not burn its full length: " + std::to_string(ticks) + " ticks, "
                            + (arena.alive(id) ? "alive" : "exploded"));
        }
    }

    void swellGoalMeasuresTheGapBetweenBoxes(const std::filesystem::path &directory) {
        Arena arena(directory);
        CreeperActor &creeper = arena.spawnCreeper(Vector3f(0.5f, 100.0f, 0.5f));
        creeper.setTarget(arena.mOwner, arena.mPlayer->getRuntimeId());
        SwellGoal::Settings settings;
        settings.mStartDistance = 2.5f;
        settings.mStopDistance = 6.0f;
        SwellGoal goal(settings);

        // centres 3 apart: a 2.4 gap, inside the start distance although the centres are farther than it
        arena.placePlayer(3.5f);
        require(std::abs(creeper.boxDistanceTo(*arena.mPlayer) - 2.4f) < 0.001f, "the box gap is not 2.4");
        require(goal.canUse(arena.mOwner, creeper), "the swell goal ignored a target 2.4 blocks from the box");
        arena.placePlayer(3.7f);
        ServerTickProbe::advance(arena.mOwner, 1);
        require(!goal.canUse(arena.mOwner, creeper), "the swell goal started for a target 2.6 blocks from the box");

        // out of sight: no start
        arena.placePlayer(3.5f);
        for (int32_t y = 100; y <= 102; y++) {
            for (int32_t z = -1; z <= 1; z++)
                arena.mLevel->setBlockState(2, y, z, BlockState("minecraft:stone"));
        }
        ServerTickProbe::advance(arena.mOwner, 1);
        require(!goal.canUse(arena.mOwner, creeper), "the swell goal started for a target behind a wall");
    }

    void flintAndSteelLightsAFuseNothingStops(const std::filesystem::path &directory) {
        Arena arena(directory);
        CreeperActor &creeper = arena.spawnCreeper(Vector3f(0.5f, 100.0f, 0.5f));
        const int64_t id = creeper.getUniqueId();
        creeper.startDefinition(arena.mOwner);
        // far out of the sensor's reach
        arena.placePlayer(12.0f);
        arena.mPlayer->getInventory().setItemInHand(arena.mOwner.createItemStack("minecraft:flint_and_steel", 1));
        require(creeper.onInteract(arena.mOwner, *arena.mPlayer), "flint and steel did not light the creeper");
        require(creeper.getComponent(EXPLODE) != nullptr, "flint and steel did not give the creeper a fuse");
        require(arena.mPlayer->getInventory().getItemInHand().mDamage == 1, "the flint and steel took no damage");

        int32_t ticks = 0;
        while (arena.alive(id) && ticks < 40) {
            arena.tick(&creeper, id);
            ++ticks;
        }
        require(!arena.alive(id), "a creeper lit with flint and steel was put out by its far target");
    }

    void lightningChargesTheFuse(const std::filesystem::path &directory) {
        Arena arena(directory);
        CreeperActor &creeper = arena.spawnCreeper(Vector3f(0.5f, 100.0f, 0.5f));
        arena.placePlayer(12.0f);
        arena.mOwner.strikeLightning(*arena.mLevel, Vector3f(0.5f, 100.0f, 0.5f));
        require(creeper.isPowered() && creeper.getFlags().get(ActorFlag::Powered),
                "lightning did not charge the creeper");
        require(creeper.getComponent("minecraft:is_charged") != nullptr,
                "lightning did not give the creeper its charged group");

        const int64_t id = creeper.getUniqueId();
        arena.placePlayer(2.6f);
        arena.tick(&creeper, id);
        const json::Value *fuse = creeper.getComponent(EXPLODE);
        const json::Value *power = fuse == nullptr ? nullptr : fuse->get("power");
        require(power != nullptr && power->number(0.0) == 6.0, "a charged creeper's fuse is not the power 6 one");
    }
}

int main() {
    const std::filesystem::path originalRoot = ServerPaths::getRoot();
    const std::filesystem::path directory =
            std::filesystem::temp_directory_path()
            / ("falcon-creepers-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        EntityDefinitions::initialize();
        litNearItsTargetAndExplodesAfterTheFuse(directory);
        backingOffKeepsTheFuseUntilTheOutsideRange(directory);
        swellGoalMeasuresTheGapBetweenBoxes(directory);
        flintAndSteelLightsAFuseNothingStops(directory);
        lightningChargesTheFuse(directory);
        std::cout << "creeper checks passed\n";
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
