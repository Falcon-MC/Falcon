#include "Network/ServerNetworkHandler.h"
#include "Scripting/BehaviorPackManager.h"
#include "World/Actor/Component/DamageOverTimeComponent.h"
#include "World/Actor/Mob/Passive/CowActor.h"
#include "Server/ServerPaths.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    const char *const PERIODIC_DAMAGE_EVENT = "minecraft:add_periodic_damage";
    const int32_t HURT_INTERVAL_TICKS = 20;

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    struct Arena {
        ServerNetworkHandler mOwner{"Damage over time", "", 1};
        Level &mLevel = mOwner.getWorlds().getDefault().getLevel(DimensionType::Overworld);

        Arena() {
            for (int32_t x = -1; x <= 1; x++) {
                for (int32_t z = -1; z <= 1; z++)
                    mLevel.insertChunk(LevelChunk(x, z)).setPopulated(true);
            }
        }

        MobActor &spawnVex() {
            const Vector3f position(0.5f, 100.0f, 0.5f);
            MobActor *vex = dynamic_cast<MobActor *>(mOwner.spawnActor(mLevel, "minecraft:vex", position));
            require(vex != nullptr, "the vex did not spawn");
            return *vex;
        }

        // as the server's actor tick does: the hurt cooldown counts down, then the mob ticks
        void tick(MobActor &mob, int32_t ticks) {
            for (int32_t i = 0; i < ticks; i++) {
                mob.tickCombat(1);
                mob.tick(mOwner);
            }
        }
    };

    int32_t countdown(MobActor &mob) {
        const auto entity = mob.getLevelEntity();
        require(static_cast<bool>(entity), "periodic damage actor is unbound");
        const auto *state = entity.try_get<DamageOverTimeComponent>();
        require(state != nullptr, "periodic damage has no live registry state");
        return state->mHurtCountdown;
    }

    void transferAndDetachPreserveCountdown() {
        Arena arena;
        MobActor &vex = arena.spawnVex();
        vex.fireEvent(arena.mOwner, PERIODIC_DAMAGE_EVENT);
        arena.tick(vex, 5);
        require(countdown(vex) == 15, "initial periodic damage countdown differs");

        const auto beforeTransfer = vex.getLevelEntity();
        {
            Level temporary("periodic-damage-transfer", 1);
            temporary.setWorldId(arena.mLevel.getWorldId());
            vex.moveToLevel(temporary);
            require(!beforeTransfer && countdown(vex) == 15, "transfer lost the live countdown");
        }
        require(!vex.getLevelEntity(), "level teardown left a registry handle");
        arena.tick(vex, 1);
        vex.moveToLevel(arena.mLevel);
        require(countdown(vex) == 14, "reattachment lost the detached tick");

        vex.setDimension(DimensionType::Nether);
        require(!vex.getLevelEntity(), "direct dimension change did not detach");
        vex.moveToLevel(arena.mLevel);
        require(countdown(vex) == 14, "direct detachment lost the countdown");
    }

    void groupReplacementAndSave(const std::filesystem::path &directory) {
        const auto packRoot = directory / "damage-pack";
        std::filesystem::create_directories(packRoot / "entities");
        std::ofstream(packRoot / "entities" / "test.json") << R"({
            "minecraft:entity": {
                "description": {"identifier": "test:periodic_damage"},
                "component_groups": {
                    "first": {"minecraft:damage_over_time": {"time_between_hurt": 1.0}},
                    "override": {"minecraft:damage_over_time": {"time_between_hurt": 0.525, "damage_per_hurt": 2.5}}
                }
            }
        })";
        BehaviorPack pack;
        pack.mPath = packRoot.string();
        EntityDefinitions::loadPacks({pack});
        {
            Arena arena;
            CowActor cow(501, "test:periodic_damage");
            cow.setUniqueId(501);
            cow.setPosition(Vector3f(0.5f, 100.0f, 0.5f));
            cow.addComponentGroup("first");
            const Tag presave = cow.saveNbt();
            require(!cow.getLevelEntity(), "saving a detached actor created a registry entity");

            cow.moveToLevel(arena.mLevel);
            arena.tick(cow, 5);
            require(countdown(cow) == 15, "initial group did not start a full countdown");
            cow.addComponentGroup("override");
            cow.removeComponentGroup("override");
            arena.tick(cow, 1);
            require(countdown(cow) == 14, "a coalesced group change reset the countdown");
            cow.addComponentGroup("override");
            arena.tick(cow, 1);
            require(countdown(cow) == 9, "override did not replace the source and truncate the interval");
            cow.removeComponentGroup("override");
            arena.tick(cow, 1);
            require(countdown(cow) == 19, "removal did not restore the previous group's full interval");
            cow.removeComponentGroup("first");
            arena.tick(cow, 1);
            require(cow.getLevelEntity().try_get<DamageOverTimeComponent>() == nullptr,
                    "removing the final source left ECS tick state");

            Tag saved;
            entt::handle unloadedEntity;
            {
                CowActor loaded(502, "test:periodic_damage");
                loaded.loadNbt(presave);
                loaded.setUniqueId(502);
                require(!loaded.getLevelEntity(), "loading an actor created a registry entity");
                loaded.moveToLevel(arena.mLevel);
                arena.tick(loaded, 5);
                require(countdown(loaded) == 15, "pre-save groups were not restored");
                saved = loaded.saveNbt();
                unloadedEntity = loaded.getLevelEntity();
            }
            require(!unloadedEntity, "unloading the actor retained its registry state");

            CowActor reloaded(503, "test:periodic_damage");
            reloaded.loadNbt(saved);
            reloaded.setUniqueId(503);
            reloaded.moveToLevel(arena.mLevel);
            arena.tick(reloaded, 1);
            require(countdown(reloaded) == 19, "saved groups did not restart periodic damage after loading");
        }
        EntityDefinitions::loadPacks({});
    }

    void untouchedWithoutComponent() {
        Arena arena;
        MobActor &vex = arena.spawnVex();
        const float health = vex.getHealth();
        arena.tick(vex, HURT_INTERVAL_TICKS * 2);
        require(vex.getHealth() == health, "a vex without minecraft:damage_over_time was hurt");
    }

    void hurtsEveryInterval() {
        Arena arena;
        MobActor &vex = arena.spawnVex();
        vex.fireEvent(arena.mOwner, PERIODIC_DAMAGE_EVENT);
        const float health = vex.getHealth();

        // the countdown starts full: no hurt before time_between_hurt has passed
        arena.tick(vex, HURT_INTERVAL_TICKS - 1);
        require(vex.getHealth() == health, "hurt before time_between_hurt");
        arena.tick(vex, 1);
        require(vex.getHealth() == health - 1.0f, "not hurt by damage_per_hurt after time_between_hurt");

        arena.tick(vex, HURT_INTERVAL_TICKS - 1);
        require(vex.getHealth() == health - 1.0f, "hurt again before the next interval");
        arena.tick(vex, 1);
        require(vex.getHealth() == health - 2.0f, "not hurt again after the next interval");
    }
}

int main() {
    const std::filesystem::path originalRoot = ServerPaths::getRoot();
    const std::filesystem::path directory =
            std::filesystem::temp_directory_path()
            / ("falcon-dot-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        EntityDefinitions::initialize();
        untouchedWithoutComponent();
        hurtsEveryInterval();
        transferAndDetachPreserveCountdown();
        groupReplacementAndSave(directory);
        std::cout << "damage over time checks passed\n";
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
