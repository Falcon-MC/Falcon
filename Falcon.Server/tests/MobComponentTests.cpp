#include "Network/ServerNetworkHandler.h"
#include "Server/PropertiesSettings.h"
#include "Server/ServerPaths.h"
#include "World/Actor/AI/Goal/LayEggGoal.h"
#include "World/Actor/AI/Goal/SwimUpForBreathGoal.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Definition/KnockbackRules.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/Systems/BlockClimberSystem.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/MobEffect.h"
#include "World/Level/Block/FrogSpawnBlock.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"

#include <chrono>
#include <cmath>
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

    bool closeTo(float value, float expected) {
        return std::fabs(value - expected) < 0.0001f;
    }

    struct Arena {
        ServerNetworkHandler mOwner{"Mob components", "", 1};
        Level *mLevel = nullptr;

        explicit Arena(const std::filesystem::path &directory) {
            const std::filesystem::path path = directory / "components.properties";
            std::ofstream(path) << "difficulty=normal\n";
            mOwner.setProperties(PropertiesSettings(path.string()));
            mLevel = &mOwner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
            for (int32_t x = -1; x <= 1; x++) {
                for (int32_t z = -1; z <= 1; z++) {
                    // the opened world has generated the chunk its random seed spawns in, and an existing chunk wins
                    // the insert
                    mLevel->dropChunk(x, z);
                    mLevel->insertChunk(LevelChunk(x, z)).setPopulated(true);
                }
            }
        }

        MobActor &spawn(const char *identifier, const Vector3f &position) {
            MobActor *mob = dynamic_cast<MobActor *>(mOwner.spawnActor(*mLevel, identifier, position));
            require(mob != nullptr, "mob did not spawn");
            return *mob;
        }
    };

    void dolphinSurfacesForBreath(const std::filesystem::path &directory) {
        Arena arena(directory);
        for (int32_t x = 0; x < 3; ++x) {
            for (int32_t z = 0; z < 3; ++z) {
                for (int32_t y = 100; y < 104; ++y)
                    arena.mLevel->setBlockState(x, y, z, BlockState("minecraft:water"));
            }
        }
        MobActor &dolphin = arena.spawn("minecraft:dolphin", Vector3f(1.5f, 100.0f, 1.5f));
        SwimUpForBreathGoal goal(dolphin.getMovementSpeed() * 1.4f, 4, 16, LiquidMaterial::Water);
        require(!goal.canUse(arena.mOwner, dolphin), "a dolphin with full supply tried to surface");
        dolphin.setAirSupply(150);
        require(!goal.canUse(arena.mOwner, dolphin), "the shallow-water breathing threshold should be exclusive");
        dolphin.setAirSupply(149);
        require(goal.canUse(arena.mOwner, dolphin), "a submerged dolphin with low air did not try to surface");
        goal.start(arena.mOwner, dolphin);
        dolphin.getNavigation().tick(arena.mOwner, dolphin);
        require(dolphin.getNavigation().getPath() != nullptr, "a dolphin found no path toward open air");
        dolphin.setAirSupply(dolphin.getMaxAirSupply());
        require(!goal.canContinueToUse(arena.mOwner, dolphin), "a dolphin with refilled air kept trying to surface");
    }

    void turtleLaysOnSand(const std::filesystem::path &directory) {
        Arena arena(directory);
        for (int32_t x = 0; x < 5; ++x) {
            for (int32_t z = 0; z < 5; ++z)
                arena.mLevel->setBlockState(x, 99, z, BlockState("minecraft:sand"));
        }
        MobActor &turtle = arena.spawn("minecraft:turtle", Vector3f(2.5f, 100.0f, 2.5f));
        BaseMoveToBlockGoal::Settings move;
        move.mSearchRange = 2;
        move.mGoalRadius = 2.0f;
        LayEggGoal goal(move, "minecraft:turtle_egg", {"minecraft:sand"}, 2, {}, {});
        require(goal.canUse(arena.mOwner, turtle), "the turtle did not find a reachable sandy site");
        goal.start(arena.mOwner, turtle);
        goal.tick(arena.mOwner, turtle);
        require(goal.canContinueToUse(arena.mOwner, turtle), "the turtle laid the egg before the delay");
        goal.tick(arena.mOwner, turtle);
        require(arena.mLevel->getBlockState(2, 100, 2).mName == "minecraft:turtle_egg", "the turtle did not lay an egg");
    }

    void frogspawnHatches(const std::filesystem::path &directory) {
        Arena arena(directory);
        Level &level = *arena.mLevel;
        const Vector3i position(2, 101, 2);
        level.setBlockState(2, 100, 2, BlockState("minecraft:water"));
        level.setBlockState(2, 101, 2, BlockState("minecraft:frog_spawn"));
        FrogSpawnBlock spawn(VanillaBlocks::FROG_SPAWN());
        require(FrogSpawnBlock::canRestAt(level, position), "frogspawn rejected source water");
        FrogSpawnBlock::scheduleHatch(level, position);
        require(level.isUpdateScheduled(position), "frogspawn did not schedule its hatch");
        spawn.onScheduledUpdate(arena.mOwner, level, position, level.getBlockState(2, 101, 2));
        require(level.getBlockState(2, 101, 2).mName == "minecraft:air", "frogspawn remained after hatching");
        int32_t tadpoles = 0;
        for (const auto &entry: arena.mOwner.getActors()) {
            if (entry.second->getTypeId() == "minecraft:tadpole")
                ++tadpoles;
        }
        require(tadpoles >= 2 && tadpoles <= 6, "frogspawn hatched an invalid number of tadpoles");
    }

    void effectImmunity(const std::filesystem::path &directory) {
        Arena arena(directory);
        MobActor &parched = arena.spawn("minecraft:parched", Vector3f(0.5f, 100.0f, 0.5f));
        require(!parched.canBeAffected(MobEffectId::Weakness), "the parched took weakness");
        require(parched.canBeAffected(MobEffectId::Poison), "the parched refused poison");

        MobActor &zombie = arena.spawn("minecraft:zombie", Vector3f(2.5f, 100.0f, 0.5f));
        require(zombie.canBeAffected(MobEffectId::Weakness), "a zombie refused weakness");
    }

    void blockClimber(const std::filesystem::path &directory) {
        Arena arena(directory);
        Level &level = *arena.mLevel;
        require(!arena.spawn("minecraft:zombie", Vector3f(4.5f, 100.0f, 4.5f)).getPhysics().mBlockClimber,
                "a zombie became a block climber");

        level.setBlockState(0, 98, 0, BlockState("minecraft:stone"));
        level.setBlockState(0, 99, 0, BlockState("minecraft:scaffolding"));
        MobActor &endermite = arena.spawn("minecraft:endermite", Vector3f(0.5f, 100.0f, 0.5f));
        require(endermite.getPhysics().mBlockClimber, "the endermite is no block climber");
        BlockClimberSystem::tick(arena.mOwner, endermite);
        const ActorFlags &flags = endermite.getFlags();
        require(flags.get(ActorFlag::OverScaffolding) && !flags.get(ActorFlag::InScaffolding),
                "standing on scaffolding was not seen");
        require(flags.get(ActorFlag::OverDescendingBlock) && !flags.get(ActorFlag::InAscendingBlock),
                "scaffolding on stone below the feet was not descending");

        level.setBlockState(0, 100, 0, BlockState("minecraft:scaffolding"));
        BlockClimberSystem::tick(arena.mOwner, endermite);
        require(flags.get(ActorFlag::InScaffolding) && flags.get(ActorFlag::InAscendingBlock),
                "scaffolding at the feet was not seen");

        // scaffolding hanging over air is no ladder
        level.setBlockState(0, 98, 0, BlockState("minecraft:air"));
        BlockClimberSystem::tick(arena.mOwner, endermite);
        require(flags.get(ActorFlag::OverScaffolding) && !flags.get(ActorFlag::OverDescendingBlock),
                "scaffolding over air counted as descending");
    }

    void mobKnockbackLift(const std::filesystem::path &directory) {
        Arena arena(directory);
        MobActor &zombie = arena.spawn("minecraft:zombie", Vector3f(0.5f, 100.0f, 0.5f));
        zombie.setMotion(Vector3f(0.0f, 0.0f, 0.0f));
        zombie.knockBack(1.0f, 0.0f, 0.4f, 1.0f);
        require(closeTo(zombie.getMotion().y, 0.48f), "a mob was not lifted by 1.2 times the power");
        require(closeTo(zombie.getMotion().x, 0.4f), "the horizontal push changed");
    }

    void drownedKnockback(const std::filesystem::path &directory) {
        Arena arena(directory);
        MobActor &drowned = arena.spawn("minecraft:drowned", Vector3f(0.5f, 100.0f, 0.5f));
        MobActor &dry = arena.spawn("minecraft:zombie", Vector3f(2.5f, 100.0f, 0.5f));
        KnockbackPreset preset;
        require(!KnockbackRules::select(arena.mOwner, drowned, dry, preset), "a target on land took the water preset");

        for (int32_t y = 100; y <= 103; y++)
            arena.mLevel->setBlockState(5, y, 0, BlockState("minecraft:water"));
        MobActor &swimmer = arena.spawn("minecraft:zombie", Vector3f(5.5f, 100.0f, 0.5f));
        require(KnockbackRules::isImmersedInWater(arena.mOwner, swimmer), "the zombie in water is not immersed");
        require(KnockbackRules::select(arena.mOwner, drowned, swimmer, preset), "the water preset was not picked");
        require(closeTo(preset.mHorizontalPower, 0.6f) && closeTo(preset.mVerticalPower, -0.6f)
                        && closeTo(preset.mVerticalVelocityCap, -0.4f),
                "the drowned preset was misread");

        swimmer.setMotion(Vector3f(0.0f, 0.0f, 0.0f));
        swimmer.knockBack(1.0f, 0.0f, preset.mHorizontalPower, preset.mVerticalPower, preset.mVerticalVelocityCap,
                          preset.mSlowdownScale);
        const Vector3f motion = swimmer.getMotion();
        require(closeTo(motion.x, 0.6f) && closeTo(motion.z, 0.0f), "the push away was not the horizontal power");
        require(closeTo(motion.y, -0.72f), "the pull down was not the vertical power times 1.2");
    }
}

int main() {
    const std::filesystem::path originalRoot = ServerPaths::getRoot();
    const std::filesystem::path directory =
            std::filesystem::temp_directory_path()
            / ("falcon-components-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        EntityDefinitions::initialize();
        dolphinSurfacesForBreath(directory);
        turtleLaysOnSand(directory);
        frogspawnHatches(directory);
        effectImmunity(directory);
        blockClimber(directory);
        drownedKnockback(directory);
        mobKnockbackLift(directory);
        std::cout << "mob component checks passed\n";
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
