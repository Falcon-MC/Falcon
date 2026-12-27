#include "CircuitTicks.h"
#include "Network/ServerNetworkHandler.h"
#include "Scripting/BehaviorPackManager.h"
#include "Server/PropertiesSettings.h"
#include "Server/ServerPaths.h"
#include "World/Actor/AI/Navigation/NodeEvaluator.h"
#include "World/Actor/AI/Navigation/PathOptions.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Movement/BandwidthOptimization.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Mob/Passive/CowActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Level/Block/BlockPaletteRegistry.h"
#include "World/Level/Block/BlockState.h"
#include "World/Level/Block/Systems/PistonSystem.h"
#include "World/Level/Block/Systems/RedstoneSystem.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/LevelGen/Biome/BiomeIds.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    const char *const SCHEDULE_GROUPS[] = {"basic_schedule", "child_schedule", "work_schedule", "farmer_schedule",
                                           "fisher_schedule", "librarian_schedule", "jobless_schedule",
                                           "wander_schedule_villager", "gather_schedule_villager",
                                           "home_schedule_villager", "bed_schedule_villager", "play_schedule_villager",
                                           "work_schedule_villager", "baby"};

    struct Arena {
        ServerNetworkHandler mOwner{"VillagerComponents", "", 1};
        Level *mLevel = nullptr;

        explicit Arena(const std::filesystem::path &directory) {
            const std::filesystem::path path = directory / "normal.properties";
            std::ofstream(path) << "difficulty=normal\n";
            mOwner.setProperties(PropertiesSettings(path.string()));
            mLevel = &mOwner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
            mLevel->setSpawnPosition(Vector3i(500, 64, 500));
            for (int32_t x = -2; x <= 2; x++) {
                for (int32_t z = -2; z <= 2; z++) {
                    // the opened world has generated the chunk its random seed spawns in, and an existing chunk wins
                    // the insert
                    mLevel->dropChunk(x, z);
                    LevelChunk &chunk = mLevel->insertChunk(LevelChunk(x, z));
                    chunk.setPopulated(true);
                    chunk.setBiome(BiomeIds::PLAINS);
                }
            }
            for (int32_t x = -10; x <= 10; ++x) {
                for (int32_t z = -10; z <= 10; ++z)
                    mLevel->setBlockState(x, 63, z, BlockState("minecraft:stone"));
            }
        }

        MobActor &adult(const Vector3f &position) {
            MobActor *mob = dynamic_cast<MobActor *>(mOwner.spawnActor(*mLevel, "minecraft:villager_v2", position));
            require(mob != nullptr, "the villager did not spawn");
            mob->startDefinition(mOwner);
            for (const char *group: SCHEDULE_GROUPS)
                mob->removeComponentGroup(group);
            mob->addComponentGroup("adult");
            mob->addComponentGroup("unskilled");
            mob->tick(mOwner);
            return *mob;
        }

        ServerPlayer &player(uint64_t runtimeId, const Vector3f &position) {
            const NetworkIdentifier id(std::to_string(runtimeId), runtimeId);
            ServerPlayer &player = mOwner.getPlayers().try_emplace(id, id, runtimeId).first->second;
            player.getAttributes() = ActorAttributes::createPlayerDefaults();
            player.moveToLevel(*mLevel);
            player.setPosition(position);
            player.setLoginState(ServerPlayer::LoginState::Spawned);
            player.getInventoryManager().attach(&player, &mOwner);
            return player;
        }

        int32_t countVillagers() {
            int32_t count = 0;
            for (const auto &entry: mOwner.getActors()) {
                if (entry.second->isAlive() && std::string(entry.second->getTypeId()) == "minecraft:villager_v2")
                    ++count;
            }
            return count;
        }
    };

    void villagersPreferPaths(Arena &arena) {
        MobActor &villager = arena.adult(Vector3f(0.5f, 64.0f, 0.5f));
        const PathOptions options = PathOptions::read(villager);
        require(options.mHasPreferredPath, "the adult has no preferred path");
        require(options.mDefaultBlockCost == 3.0f && options.mJumpCost == 20.0f, "the adult path costs were not read");

        arena.mLevel->setBlockState(2, 63, 0, BlockState("minecraft:grass_block"));
        arena.mLevel->setBlockState(3, 63, 0, BlockState("minecraft:cobblestone"));
        NodeEvaluator evaluator;
        evaluator.prepare(*arena.mLevel, villager, villager.getSize(), villager.getPosition(), options);
        require(evaluator.costOf(PathNodeType::Ground, Vector3i(2, 64, 0)) == 3.0f,
                "an unlisted block did not cost the default");
        require(evaluator.costOf(PathNodeType::Ground, Vector3i(3, 64, 0)) == 1.0f,
                "a listed block did not cost its own");
        require(evaluator.jumpCost(Vector3i(0, 64, 0), Vector3i(1, 65, 0)) == 20.0f, "a jump did not cost its own");
        require(evaluator.jumpCost(Vector3i(0, 64, 0), Vector3i(1, 64, 0)) == 0.0f, "a level step cost a jump");

        MobActor &plain = *dynamic_cast<MobActor *>(
                arena.mOwner.spawnActor(*arena.mLevel, "minecraft:pig", Vector3f(5.5f, 64.0f, 5.5f)));
        const PathOptions pigOptions = PathOptions::read(plain);
        NodeEvaluator pigEvaluator;
        pigEvaluator.prepare(*arena.mLevel, plain, plain.getSize(), plain.getPosition(), pigOptions);
        require(pigEvaluator.costOf(PathNodeType::Ground, Vector3i(2, 64, 0)) == 0.0f
                        && pigEvaluator.jumpCost(Vector3i(0, 64, 0), Vector3i(1, 65, 0)) == 0.0f,
                "a mob without preferred_path paid for blocks");
    }

    void pistonsPushVillagers(Arena &arena) {
        const Vector3i piston(-5, 64, -5);
        BlockState state("minecraft:piston");
        const Tag *defaults = BlockPaletteRegistry::getInstance().getDefaultStates("minecraft:piston");
        require(defaults != nullptr, "the piston has no default state");
        state.mStates = *defaults;
        state.mStates.putInt("facing_direction", 1);
        arena.mLevel->setBlockState(piston.x, piston.y, piston.z, state);
        require(PistonSystem::getPistonFace(state) == RedstoneFace::UP, "facing_direction 1 is not up");

        MobActor &villager = arena.adult(Vector3f(-4.5f, 65.0f, -4.5f));
        arena.mLevel->setBlockState(piston.x + 1, piston.y, piston.z, BlockState("minecraft:redstone_block"));
        settleCircuit(arena.mOwner, *arena.mLevel);
        for (int tick = 0; tick < 2; ++tick)
            PistonSystem::tick(arena.mOwner, *arena.mLevel);
        require(PistonSystem::isExtended(*arena.mLevel, piston, state), "the powered piston did not extend");
        require(villager.getPosition().y == 66.0f, "the extending piston did not push the villager up");
    }

    void eggHatchesABaby(Arena &arena) {
        MobActor &villager = arena.adult(Vector3f(5.5f, 64.0f, -5.5f));
        ServerPlayer &player = arena.player(77, Vector3f(5.5f, 64.0f, -3.5f));
        player.getInventory().setItemInHand(arena.mOwner.createItemStack("minecraft:pig_spawn_egg", 2));
        const int32_t before = arena.countVillagers();
        villager.onInteract(arena.mOwner, player);
        require(arena.countVillagers() == before, "another mob's egg hatched a villager");

        player.getInventory().setItemInHand(arena.mOwner.createItemStack("minecraft:villager_spawn_egg", 2));
        require(villager.onInteract(arena.mOwner, player), "a villager egg used on a villager did nothing");
        require(arena.countVillagers() == before + 1, "the egg hatched no baby");
        require(player.getInventory().getItemInHand().mCount == 1, "the egg was not used up");
    }
}

namespace {
    // three quarters of max_dropped_ticks at the edge, scaled down by the distance inside it
    void bandwidthGapGrowsWithDistance() {
        BandwidthOptimization::Values values;
        values.mMaxOptimizedDistance = 80.0f;
        values.mMaxDroppedTicks = 10;
        require(BandwidthOptimization::allowedGap(values, 0.0f) == 0, "a viewer on the actor got a gap");
        require(BandwidthOptimization::allowedGap(values, 40.0f) == 3, "half the distance did not give 3 ticks");
        require(BandwidthOptimization::allowedGap(values, 200.0f) == 7, "past the distance did not give 7 ticks");
        values.mMaxOptimizedDistance = 0.0f;
        values.mMaxDroppedTicks = 0;
        require(BandwidthOptimization::allowedGap(values, 30.0f) == 0, "a zeroed entry still dropped ticks");
    }

    void compiledBandwidthSettings(Arena &arena, const std::filesystem::path &directory) {
        const auto packRoot = directory / "bandwidth-pack";
        std::filesystem::create_directories(packRoot / "entities");
        std::ofstream(packRoot / "entities" / "bandwidth.json") << R"({
            "minecraft:entity": {
                "description": {"identifier": "test:bandwidth"},
                "components": {"minecraft:conditional_bandwidth_optimization": {
                    "default_values": {"max_optimized_distance": 55.5, "max_dropped_ticks": 6.9,
                                       "use_motion_prediction_hints": true},
                    "conditional_values": [
                        {"conditional_values": {"any_of": []}, "max_dropped_ticks": 99},
                        {"conditional_values": {"test": "on_ground", "value": true}, "max_dropped_ticks": 3.9},
                        {"conditional_values": {"test": "on_ground", "value": true}, "max_optimized_distance": 1}
                    ]
                }},
                "component_groups": {
                    "custom": {"minecraft:conditional_bandwidth_optimization": {
                        "default_values": {"max_dropped_ticks": 12},
                        "conditional_values": [{"max_optimized_distance": "invalid",
                                                "use_motion_prediction_hints": 1}]
                    }},
                    "malformed": {"minecraft:conditional_bandwidth_optimization": {
                        "default_values": {"max_optimized_distance": 21},
                        "conditional_values": {}
                    }}
                }
            }
        })";
        std::ofstream(packRoot / "entities" / "group-only.json") << R"({
            "minecraft:entity": {
                "description": {"identifier": "test:bandwidth_group_only"},
                "component_groups": {"custom": {"minecraft:conditional_bandwidth_optimization": {}}}
            }
        })";
        BehaviorPack pack;
        pack.mPath = packRoot.string();
        EntityDefinitions::loadPacks({pack});
        {
            CowActor mob(9100, "test:bandwidth");
            ServerActor nonMob(9101, "test:bandwidth");
            BandwidthOptimization::Values values;
            const auto matches = [&](const ServerActor &actor, float distance, int64_t droppedTicks, bool hints) {
                return BandwidthOptimization::valuesOf(arena.mOwner, actor, values)
                       && values.mMaxOptimizedDistance == distance && values.mMaxDroppedTicks == droppedTicks
                       && values.mUseMotionPredictionHints == hints;
            };
            for (ServerActor *actor: {static_cast<ServerActor *>(&mob), &nonMob}) {
                actor->setOnGround(false);
                require(matches(*actor, 55.5f, 6, true), "missing matches did not use the base section");
                actor->setOnGround(true);
                require(matches(*actor, 80.0f, 3, false),
                        "the first dynamic match did not replace every value with rule defaults");
            }

            mob.addComponentGroup("custom");
            require(matches(mob, 80.0f, 10, false) && matches(nonMob, 80.0f, 3, false),
                    "an unfiltered rule did not match or affected a non-mob's base definition");
            mob.addComponentGroup("malformed");
            require(matches(mob, 21.0f, 10, false), "a malformed rule list did not use the group defaults");
            mob.removeComponentGroup("malformed");
            mob.removeComponentGroup("custom");
            require(matches(mob, 80.0f, 3, false), "removing active groups did not restore the base setting");

            ServerActor groupOnly(9102, "test:bandwidth_group_only");
            require(!BandwidthOptimization::valuesOf(arena.mOwner, groupOnly, values) && values.mMaxDroppedTicks == 3,
                    "a non-mob read a group component or changed values without a base component");
        }
        EntityDefinitions::loadPacks({});
    }

    // minecraft:persistent keeps a mob even when it came from the natural spawner
    void persistentComponentKeepsTheMob(Arena &arena) {
        MobActor &villager = arena.adult(Vector3f(0.5f, 64.0f, 0.5f));
        villager.setPersistent(false);
        require(villager.isPersistent(), "a villager without the persistent flag lost minecraft:persistent");

        MobActor *cow = dynamic_cast<MobActor *>(
                arena.mOwner.spawnActor(*arena.mLevel, "minecraft:cow", Vector3f(3.5f, 64.0f, 3.5f)));
        require(cow != nullptr, "the cow did not spawn");
        cow->startDefinition(arena.mOwner);
        cow->setPersistent(false);
        require(!cow->isPersistent(), "a cow without minecraft:persistent stayed persistent");
    }
}

int main() {
    const std::filesystem::path originalRoot = ServerPaths::getRoot();
    const std::filesystem::path directory =
            std::filesystem::temp_directory_path()
            / ("falcon-villager-components-"
               + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        EntityDefinitions::initialize();
        BlockPaletteRegistry::getInstance().initialize();
        Arena arena(directory);
        villagersPreferPaths(arena);
        pistonsPushVillagers(arena);
        eggHatchesABaby(arena);
        persistentComponentKeepsTheMob(arena);
        bandwidthGapGrowsWithDistance();
        compiledBandwidthSettings(arena, directory);
        std::cout << "villager component checks passed\n";
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
