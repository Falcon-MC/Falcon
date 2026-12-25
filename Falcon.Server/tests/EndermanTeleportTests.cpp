#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/LevelEventGenericPacket.h"
#include "Scripting/BehaviorPackManager.h"
#include "Server/PropertiesSettings.h"
#include "Server/ServerPaths.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Mob/Passive/CowActor.h"
#include "World/Level/Block/BlockState.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>

namespace {
    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    // an arrow sends the enderman onto the floor inside its 32 block cube; a snowball is left to hit
    void dodge(const std::filesystem::path &directory) {
        ServerNetworkHandler owner("Enderman teleport", "", 1);
        const std::filesystem::path path = directory / "normal.properties";
        std::ofstream(path) << "difficulty=normal\n";
        owner.setProperties(PropertiesSettings(path.string()));
        Level &level = owner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
        for (int32_t x = -2; x <= 1; x++) {
            for (int32_t z = -2; z <= 1; z++) {
                // the opened world has generated the chunk its random seed spawns in, and an existing chunk
                // wins the insert
                level.dropChunk(x, z);
                level.insertChunk(LevelChunk(x, z)).setPopulated(true);
            }
        }
        for (int32_t x = -24; x <= 24; ++x) {
            for (int32_t z = -24; z <= 24; ++z)
                level.setBlockState(x, 60, z, BlockState("minecraft:stone"));
        }

        auto *enderman = dynamic_cast<MobActor *>(
                owner.spawnActor(level, "minecraft:enderman", Vector3f(0.5f, 61.0f, 0.5f)));
        require(enderman != nullptr, "the enderman did not spawn");
        enderman->setPosition(Vector3f(0.5f, 61.0f, 0.5f));

        ServerActor *snowball = owner.spawnActor(level, "minecraft:snowball", Vector3f(0.5f, 62.0f, 3.5f));
        require(snowball != nullptr, "the snowball did not spawn");
        require(!enderman->dodgeProjectile(owner, *snowball), "a snowball made the enderman teleport");

        std::optional<LevelEventGenericPacket> trail;
        level.setPacketBroadcaster([&trail](Level &, const Vector3f &, const Packet &packet) {
            if (const auto *event = dynamic_cast<const LevelEventGenericPacket *>(&packet))
                trail = *event;
        });
        ServerActor *arrow = owner.spawnActor(level, "minecraft:arrow", Vector3f(0.5f, 62.0f, 3.5f));
        require(arrow != nullptr, "the arrow did not spawn");
        require(enderman->dodgeProjectile(owner, *arrow), "the enderman did not dodge the arrow");
        const Vector3f landed = enderman->getPosition();
        require(landed.y == 61.0f, "the enderman did not land on the floor");
        require(std::fabs(landed.x - 0.5f) <= 16.0f && std::fabs(landed.z - 0.5f) <= 16.0f,
                "the enderman left its teleport cube");

        // the teleport trail: from the old spot to the middle of the landing block, 128 particles
        require(trail.has_value() && trail->mEventId == 2023, "the teleport sent no trail");
        require(trail->mData.getFloat("Startx") == 0.5f && trail->mData.getFloat("Starty") == 61.0f
                        && trail->mData.getFloat("Startz") == 0.5f,
                "the trail did not start where the enderman stood");
        require(trail->mData.getFloat("Endx") == std::floor(landed.x) + 0.5f
                        && trail->mData.getFloat("Endy") == 61.5f
                        && trail->mData.getFloat("Endz") == std::floor(landed.z) + 0.5f,
                "the trail did not end in the middle of the landing block");
        require(trail->mData.getInt("Count") == 128 && trail->mData.getFloat("DirScale") == 0.2f,
                "the trail count or direction scale is not the game's");
        require(trail->mData.getFloat("Variationx") > 0.0f && trail->mData.getFloat("Variationy") > 0.0f,
                "the trail has no spread from the enderman's size");
    }
    void randomCountdownFollowsTheActor(const std::filesystem::path &directory) {
        const auto packRoot = directory / "teleport-pack";
        std::filesystem::create_directories(packRoot / "entities");
        std::ofstream(packRoot / "entities" / "teleport.json") << R"({
            "minecraft:entity": {
                "description": {"identifier": "test:teleport"},
                "component_groups": {
                    "timed": {"minecraft:teleport": {
                        "light_teleport_chance": 0, "dark_teleport_chance": 0,
                        "target_teleport_chance": 0, "target_distance": 1,
                        "random_teleport_cube": [0, 0, 0],
                        "min_random_teleport_time": 0.15, "max_random_teleport_time": 0.15,
                        "teleports_on_projectile_hit": true,
                        "projectile_filter": {"test": "is_family", "subject": "other", "value": "snowball"}
                    }},
                    "disabled": {"minecraft:teleport": {
                        "light_teleport_chance": 0, "dark_teleport_chance": 0, "random_teleports": false,
                        "random_teleport_cube": [0, 0, 0]
                    }},
                    "light": {"minecraft:teleport": {
                        "light_teleport_chance": 1, "dark_teleport_chance": 1, "random_teleports": false,
                        "random_teleport_cube": [0, 0, 0]
                    }}
                }
            }
        })";
        BehaviorPack pack;
        pack.mPath = packRoot.string();
        EntityDefinitions::loadPacks({pack});

        {
            ServerNetworkHandler owner("Teleport countdown", "", 1);
            Level &level = owner.getWorlds().getDefault().getOverworld();
            level.insertChunk(LevelChunk(0, 0)).setPopulated(true);
            level.setBlockState(2, 60, 2, BlockState("minecraft:stone"));
            CowActor cow(501, "test:teleport");
            cow.getAttributes() = ActorAttributes::createActorDefaults();
            const Vector3f from(2.5f, 65.0f, 2.5f);
            cow.setPosition(from);
            cow.moveToLevel(level);
            cow.addComponentGroup("timed");

            auto *snowball = owner.spawnActor(level, "minecraft:snowball", Vector3f(2.5f, 61.0f, 5.5f));
            require(snowball != nullptr && cow.dodgeProjectile(owner, *snowball) && cow.getPosition().y == 61.0f,
                    "the authored projectile filter did not override the snowball exclusion");
            require(!cow.getLevelEntity().all_of<TeleportComponent>(),
                    "a projectile dodge allocated the normal random countdown");

            MobTeleport teleport;
            const auto countdown = [&] {
                return cow.getLevelEntity().get<TeleportComponent>().mCountdown;
            };
            cow.setPosition(from);
            teleport.tick(owner, cow);
            require(cow.getPosition().y == 61.0f && countdown() == 3,
                    "the first random teleport did not use the compiled cube and interval");
            {
                Level temporary("teleport-transfer", 1);
                temporary.setWorldId(level.getWorldId());
                cow.moveToLevel(temporary);
                require(countdown() == 3, "a level transfer restarted the countdown");
            }
            cow.moveToLevel(level);

            auto *target = owner.spawnActor(level, "minecraft:pig", Vector3f(2.5f, 61.0f, 5.5f));
            require(target != nullptr, "the teleport fixture target did not spawn");
            cow.setTarget(owner, target->getRuntimeId());
            cow.setPosition(from);
            teleport.tick(owner, cow);
            require(cow.getPosition() == from && countdown() == 3, "target tracking advanced the random countdown");
            cow.clearTarget();

            cow.addComponentGroup("disabled");
            teleport.tick(owner, cow);
            require(cow.getPosition() == from && countdown() == 3, "disabling random teleports changed the timer");
            require(cow.randomTeleport(owner) && cow.getPosition().y == 61.0f && countdown() == 3,
                    "an explicit random teleport obeyed or advanced the tick countdown");
            cow.removeComponentGroup("disabled");

            cow.addComponentGroup("light");
            cow.setPosition(from);
            teleport.tick(owner, cow);
            require(cow.getPosition().y == 61.0f && countdown() == 3,
                    "the light-triggered branch advanced the random countdown");
            cow.removeComponentGroup("light");

            cow.setPosition(from);
            teleport.tick(owner, cow);
            teleport.tick(owner, cow);
            require(cow.getPosition() == from && countdown() == 1, "restoring the component restarted its countdown");
            teleport.tick(owner, cow);
            require(cow.getPosition().y == 61.0f && countdown() == 3, "the resumed countdown missed its due teleport");

            CowActor restored(502, "test:teleport");
            restored.getAttributes() = ActorAttributes::createActorDefaults();
            restored.loadNbt(cow.saveNbt());
            restored.moveToLevel(level);
            restored.setPosition(from);
            require(restored.isAlive() && restored.hasComponentGroup("timed"),
                    "the restored mob lacked health or its timed teleport group");
            const auto restoredEntity = restored.getLevelEntity();
            require(!restoredEntity.all_of<TeleportComponent>(),
                    "a transient teleport countdown persisted in NBT");
            teleport.tick(owner, restored);
            const auto *state = restoredEntity.try_get<TeleportComponent>();
            require(restored.getPosition().y == 61.0f && state != nullptr && state->mCountdown == 3,
                    "a loaded mob did not begin with a fresh countdown");
        }

        EntityDefinitions::loadPacks({});
    }

    // the 1.26.70 fields: how far toward the target and how much spread, and whether water may be landed in
    void targetDistanceAndLiquid(const std::filesystem::path &directory) {
        const auto packRoot = directory / "teleport-fields-pack";
        std::filesystem::create_directories(packRoot / "entities");
        std::ofstream(packRoot / "entities" / "teleport.json") << R"({
            "minecraft:entity": {
                "description": {"identifier": "test:teleport_fields"},
                "component_groups": {
                    "toward": {"minecraft:teleport": {
                        "light_teleport_chance": 0, "dark_teleport_chance": 0, "random_teleports": false,
                        "target_distance": 1, "target_teleport_chance": 1,
                        "target_teleport_distance": [4, 4], "target_teleport_offset": [0, 0, 0],
                        "on_teleport_sound": "undefined"
                    }},
                    "dry": {"minecraft:teleport": {
                        "light_teleport_chance": 0, "dark_teleport_chance": 0, "random_teleports": false,
                        "random_teleport_cube": [0, 0, 0]
                    }},
                    "wet": {"minecraft:teleport": {
                        "light_teleport_chance": 0, "dark_teleport_chance": 0, "random_teleports": false,
                        "random_teleport_cube": [0, 0, 0], "can_teleport_into_liquid": true
                    }}
                }
            }
        })";
        BehaviorPack pack;
        pack.mPath = packRoot.string();
        EntityDefinitions::loadPacks({pack});

        {
            ServerNetworkHandler owner("Teleport fields", "", 1);
            Level &level = owner.getWorlds().getDefault().getOverworld();
            for (int32_t x = -1; x <= 0; x++) {
                for (int32_t z = -1; z <= 1; z++)
                    level.insertChunk(LevelChunk(x, z)).setPopulated(true);
            }
            for (int32_t x = -8; x <= 8; ++x) {
                for (int32_t z = -8; z <= 24; ++z)
                    level.setBlockState(x, 60, z, BlockState("minecraft:stone"));
            }

            CowActor cow(601, "test:teleport_fields");
            cow.getAttributes() = ActorAttributes::createActorDefaults();
            const Vector3f from(0.5f, 61.0f, 0.5f);
            cow.setPosition(from);
            cow.moveToLevel(level);
            cow.addComponentGroup("toward");
            auto *target = owner.spawnActor(level, "minecraft:pig", Vector3f(0.5f, 61.0f, 16.5f));
            require(target != nullptr, "the teleport target did not spawn");
            cow.setTarget(owner, target->getRuntimeId());

            MobTeleport teleport;
            teleport.tick(owner, cow);
            // the step follows the line from the target's eye to the middle of the mob
            const float dy = from.y + cow.getSize().mHeight * 0.5f - (61.0f + target->getSize().mHeight * 0.85f);
            const float dz = from.z - 16.5f;
            const float length = std::sqrt(dy * dy + dz * dz);
            const Vector3f moved = cow.getPosition();
            require(moved.x == 0.5f && moved.y == 61.0f && std::fabs(moved.z - (from.z - dz / length * 4.0f)) < 0.001f,
                    "the mob did not step the target_teleport_distance toward its target, without offset");
            cow.clearTarget();
            cow.removeComponentGroup("toward");

            level.setBlockState(0, 61, 0, BlockState("minecraft:water"));
            cow.setPosition(from);
            cow.addComponentGroup("dry");
            require(!cow.randomTeleport(owner) && cow.getPosition() == from, "the mob teleported into water");
            cow.removeComponentGroup("dry");
            cow.addComponentGroup("wet");
            require(cow.randomTeleport(owner) && cow.getPosition() == from,
                    "can_teleport_into_liquid did not allow the water");
        }

        EntityDefinitions::loadPacks({});
    }
}

int main() {
    const std::filesystem::path originalRoot = ServerPaths::getRoot();
    const std::filesystem::path directory = std::filesystem::temp_directory_path()
                                            / ("falcon-enderman-teleport-"
                                               + std::to_string(
                                                       std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        EntityDefinitions::initialize();
        dodge(directory);
        randomCountdownFollowsTheActor(directory);
        targetDistanceAndLiquid(directory);
        std::cout << "enderman teleport checks passed\n";
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
