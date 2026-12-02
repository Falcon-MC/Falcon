#include "Network/ServerNetworkHandler.h"
#include "Scripting/BehaviorPackManager.h"
#include "Server/PropertiesSettings.h"
#include "Server/ServerPaths.h"
#include "World/Actor/AI/Goal/BreedGoal.h"
#include "World/Actor/AI/Goal/LayEggGoal.h"
#include "World/Actor/AI/Goal/PlayDeadGoal.h"
#include "World/Actor/AI/Goal/SwimUpForBreathGoal.h"
#include "World/Actor/AI/Goal/TimerFlagGoal.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Definition/KnockbackRules.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Mob/MobEntitySpawner.h"
#include "World/Actor/Mob/Passive/CowActor.h"
#include "World/Actor/AI/Goal/SearchAndDigGoal.h"
#include "World/Actor/Movement/Systems/BlockClimberSystem.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/MobEffect.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/FrogSpawnBlock.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

class ServerTickProbe {
public:
    static void advance(ServerNetworkHandler &owner) {
        ++owner.mCurrentTick;
    }
};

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

    void axolotlPlaysDeadAfterAllowedDamage(const std::filesystem::path &directory) {
        Arena arena(directory);
        for (int32_t y = 100; y < 103; ++y)
            arena.mLevel->setBlockState(2, y, 2, BlockState("minecraft:water"));
        MobActor &axolotl = arena.spawn("minecraft:axolotl", Vector3f(2.5f, 100.0f, 2.5f));
        MobActor &drowned = arena.spawn("minecraft:drowned", Vector3f(3.5f, 100.0f, 2.5f));
        PlayDeadGoal::Settings settings;
        settings.mDamageCauses = {"entity_attack"};
        settings.mFilters = std::shared_ptr<json::Value>(json::parse(R"({"test":"in_water","value":true})"));
        settings.mDuration = 200;
        settings.mForceBelowHealth = 8;
        settings.mRegeneration = true;
        PlayDeadGoal goal(std::move(settings));
        axolotl.setHealth(7);
        ActorDamageSource source;
        source.mCause = "fall";
        axolotl.setLastHurtSource(source);
        axolotl.onDamaged(arena.mOwner, nullptr);
        require(!goal.canUse(arena.mOwner, axolotl), "a fall triggered play-dead");
        source.mCause = "entity_attack";
        axolotl.setLastHurtSource(source);
        axolotl.onDamaged(arena.mOwner, &drowned);
        require(goal.canUse(arena.mOwner, axolotl), "valid damage at low health did not trigger play-dead");
        goal.start(arena.mOwner, axolotl);
        require(axolotl.getFlags().get(ActorFlag::PlayingDead) && axolotl.hasEffect(MobEffectId::Regeneration)
                        && !drowned.canTarget(axolotl),
                "playing dead omitted its flag, regeneration or targeting protection");
        goal.stop(arena.mOwner, axolotl);
        require(!axolotl.getFlags().get(ActorFlag::PlayingDead) && drowned.canTarget(axolotl),
                "an axolotl stayed untargetable after play-dead");
    }

    void frogCroaksOnLand(const std::filesystem::path &directory) {
        Arena arena(directory);
        MobActor &frog = arena.spawn("minecraft:frog", Vector3f(2.5f, 100.0f, 2.5f));
        const auto dry = std::shared_ptr<json::Value>(json::parse(R"({"test":"in_water","value":false})"));
        TimerFlagGoal delay(ActorFlag::Croaking, 1, 1, 200, 200, {}, {}, 0, dry, true);
        require(!delay.canUse(arena.mOwner, frog), "croaking skipped its initial interval");
        TimerFlagGoal croak(ActorFlag::Croaking, 1, 1, 0, 0, {}, {}, 0, dry, true);
        require(croak.canUse(arena.mOwner, frog), "a dry frog did not croak");
        croak.start(arena.mOwner, frog);
        require(frog.getFlags().get(ActorFlag::Croaking), "the croak flag was not sent");
        for (int32_t y = 100; y < 103; ++y)
            arena.mLevel->setBlockState(2, y, 2, BlockState("minecraft:water"));
        require(!croak.canContinueToUse(arena.mOwner, frog), "a frog kept croaking underwater");
        croak.stop(arena.mOwner, frog);
        require(!frog.getFlags().get(ActorFlag::Croaking), "the croak flag stayed set");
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

    void frogBreedingEnablesEggLaying(const std::filesystem::path &directory) {
        Arena arena(directory);
        const NetworkIdentifier id("frog breeder", 99);
        auto &player = arena.mOwner.getPlayers().try_emplace(id, id, 99).first->second;
        player.moveToLevel(*arena.mLevel);
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.getInventoryManager().attach(&player, &arena.mOwner);
        MobActor &first = arena.spawn("minecraft:frog", Vector3f(2.5f, 100.0f, 2.5f));
        MobActor &second = arena.spawn("minecraft:frog", Vector3f(3.5f, 100.0f, 2.5f));
        for (auto *frog: {&first, &second}) {
            frog->startDefinition(arena.mOwner);
            player.getInventory().setItem(0, arena.mOwner.createItemStack("minecraft:slime_ball", 1));
            require(frog->onInteract(arena.mOwner, player) && frog->isInLove(), "a frog did not accept a slimeball");
        }
        BreedGoal breed(1.0f);
        require(breed.canUse(arena.mOwner, first), "the frogs did not find each other");
        breed.start(arena.mOwner, first);
        for (int32_t tick = 0; tick < 60; ++tick)
            breed.tick(arena.mOwner, first);
        require(!first.isInLove() && !second.isInLove() && first.getComponent("minecraft:behavior.lay_egg") != nullptr,
                "breeding did not activate egg laying");
        for (const auto &entry: arena.mOwner.getActors())
            require(entry.second->getTypeId() != "minecraft:tadpole", "breeding skipped frogspawn");
    }

    void breedablePackRules(const std::filesystem::path &directory) {
        const auto packRoot = directory / "breeding-pack";
        std::filesystem::create_directories(packRoot / "entities");
        std::ofstream(packRoot / "entities" / "breeding.json") << R"({
            "minecraft:entity": {
                "description": {"identifier": "test:breeding"},
                "components": {
                    "minecraft:ageable": {"duration": 1200, "feed_items": "minecraft:carrot"},
                    "minecraft:breedable": {"breed_items": "minecraft:wheat"},
                    "minecraft:tameable": {"tame_items": "minecraft:carrot"}
                },
                "component_groups": {
                    "baby": {"minecraft:is_baby": {}, "minecraft:ageable": {
                        "duration": 0.5, "feed_items": [{"item": "minecraft:wheat"}], "grow_up": "test:grow_up"
                    }},
                    "gated": {"minecraft:breedable": {
                        "breed_items": "minecraft:wheat", "require_tame": true, "require_full_health": true
                    }},
                    "closed": {"minecraft:breedable": {"breeds_with": {}}},
                    "single": {"minecraft:breedable": {"breeds_with":
                        {"mate_type": "minecraft:frog", "baby_type": "minecraft:tadpole", "minecraft:cow": {}}
                    }},
                    "keyed": {"minecraft:breedable": {"breeds_with": {"minecraft:frog": "test:selected_entry"}}},
                    "array": {"minecraft:breedable": {"breeds_with": [
                        {"mate_type": "minecraft:frog", "baby_type": "minecraft:pig", "breed_event": "test:selected_entry"},
                        {"mate_type": "minecraft:frog", "baby_type": "minecraft:cow", "breed_event": "test:wrong_entry"}
                    ]}},
                    "pregnant": {"minecraft:breedable": {"causes_pregnancy": true, "breeds_with": {
                        "mate_type": "minecraft:frog", "breed_event": "test:wrong_entry"
                    }}}
                },
                "events": {
                    "test:grow_up": {"remove": {"component_groups": ["baby"]}, "add": {"component_groups": ["grown"]}},
                    "test:selected_entry": {"add": {"component_groups": ["selected_entry"]}},
                    "test:wrong_entry": {"add": {"component_groups": ["wrong_entry"]}}
                }
            }
        })";
        Arena arena(directory);
        BehaviorPack pack;
        pack.mPath = packRoot.string();
        EntityDefinitions::loadPacks({pack});
        require(EntityDefinitions::find("test:breeding") != nullptr, "the breeding test pack did not load");

        const NetworkIdentifier id("pack breeder", 99);
        auto &player = arena.mOwner.getPlayers().try_emplace(id, id, 99).first->second;
        player.moveToLevel(*arena.mLevel);
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.getInventoryManager().attach(&player, &arena.mOwner);
        player.getInventory().setItem(0, arena.mOwner.createItemStack("minecraft:wheat", 3));

        CowActor first(501, "test:breeding");
        first.getAttributes() = ActorAttributes::createActorDefaults();
        first.applyDefaults(arena.mOwner.getProperties().getDifficulty());
        first.setPosition(Vector3f(2.5f, 100.0f, 2.5f));
        first.addComponentGroup("baby");
        require(first.onInteract(arena.mOwner, player) && first.saveNbt().getInt("AgeTicks", 0) == 1
                        && player.getInventory().getItemInHand().mCount == 2 && !first.isInLove(),
                "the active ageable group did not feed the baby without starting love");

        CowActor reloaded(502, "test:breeding");
        reloaded.getAttributes() = ActorAttributes::createActorDefaults();
        reloaded.loadNbt(first.saveNbt());
        reloaded.setUniqueId(502);
        reloaded.moveToLevel(*arena.mLevel);
        for (int tick = 0; tick < 8; ++tick)
            reloaded.tick(arena.mOwner);
        require(reloaded.hasComponentGroup("baby"), "restoring a fed baby shortened the compiled duration");
        reloaded.tick(arena.mOwner);
        require(!reloaded.hasComponentGroup("baby") && reloaded.hasComponentGroup("grown")
                        && reloaded.saveNbt().getInt("AgeTicks", -1) == 0,
                "the active growth event missed its tick or failed to reset the saved age");

        reloaded.addComponentGroup("gated");
        reloaded.onInteract(arena.mOwner, player);
        require(!reloaded.isInLove(), "an untamed adult accepted gated breeding food");
        require(reloaded.tameTo(arena.mOwner, player, "minecraft:tameable", false), "the fixture could not tame the adult");
        reloaded.setHealth(reloaded.getMaxHealth() - 1.0f);
        reloaded.onInteract(arena.mOwner, player);
        require(!reloaded.isInLove(), "a hurt adult accepted gated breeding food");
        reloaded.setHealth(reloaded.getMaxHealth());
        require(reloaded.onInteract(arena.mOwner, player) && reloaded.isInLove(),
                "the fully healed tame adult rejected its breeding food");
        reloaded.removeComponentGroup("gated");
        reloaded.setPosition(Vector3f(2.5f, 100.0f, 2.5f));
        reloaded.setMotion(Vector3f(0.0f, 0.0f, 0.0f));

        MobActor &frog = arena.spawn("minecraft:frog", Vector3f(3.0f, 100.0f, 2.5f));
        frog.startDefinition(arena.mOwner);
        player.getInventory().setItem(0, arena.mOwner.createItemStack("minecraft:slime_ball", 1));
        require(frog.onInteract(arena.mOwner, player) && frog.isInLove(), "the mate did not enter love mode");
        BreedGoal breed(1.0f);
        require(!breed.canUse(arena.mOwner, reloaded) && !reloaded.getBreedable()->mHasMateRules,
                "absent mate rules allowed another species");
        reloaded.addComponentGroup("closed");
        require(!breed.canUse(arena.mOwner, reloaded) && reloaded.getBreedable()->mHasMateRules,
                "an explicit empty mate list was treated as absent");
        reloaded.addComponentGroup("single");
        require(breed.canUse(arena.mOwner, reloaded) && reloaded.getBreedable()->findMate("minecraft:cow") == nullptr,
                "the single mate object was treated as a keyed list");
        reloaded.addComponentGroup("keyed");
        const auto *keyed = reloaded.getBreedable()->findMate("minecraft:frog");
        require(breed.canUse(arena.mOwner, reloaded) && keyed != nullptr && keyed->mTrigger->isString(),
                "the keyed mate object lost its direct event");

        reloaded.addComponentGroup("array");
        require(breed.canUse(arena.mOwner, reloaded), "the array rules did not select the mate");
        int callbacks = 0;
        arena.mOwner.getEventBus().before().mActorBreed.subscribe([&](ActorBreedBeforeEvent &event) {
            ++callbacks;
            require(!event.mParent.isInLove() && !event.mPartner.isInLove() && event.mBabyType == "minecraft:pig",
                    "the breeding hook ran before clearing love or did not use the first matching mate");
            reloaded.addComponentGroup("pregnant");
        });
        breed.start(arena.mOwner, reloaded);
        for (int tick = 0; tick < 60; ++tick)
            breed.tick(arena.mOwner, reloaded);
        require(callbacks == 1 && reloaded.hasComponentGroup("selected_entry") && !reloaded.hasComponentGroup("wrong_entry"),
                "the breeding hook did not reselect pregnancy while keeping the chosen mate event");
    }

    void frogLaysOverSourceWater(const std::filesystem::path &directory) {
        Arena arena(directory);
        for (int32_t x = 0; x < 5; ++x) {
            for (int32_t z = 0; z < 5; ++z) {
                arena.mLevel->setBlockState(x, 98, z, BlockState("minecraft:stone"));
                arena.mLevel->setBlockState(x, 99, z, BlockState("minecraft:water"));
            }
        }
        MobActor &frog = arena.spawn("minecraft:frog", Vector3f(2.5f, 99.0f, 2.5f));
        BaseMoveToBlockGoal::Settings move;
        move.mSearchRange = 2;
        move.mSearchHeight = 2;
        move.mGoalRadius = 1.7f;
        LayEggGoal goal(move, "minecraft:frog_spawn", {"minecraft:water"}, 1, {}, {});
        require(goal.canUse(arena.mOwner, frog), "the frog did not find a source-water site");
        goal.start(arena.mOwner, frog);
        goal.tick(arena.mOwner, frog);
        const Vector3i spawn(2, 100, 2);
        require(arena.mLevel->getBlockState(spawn.x, spawn.y, spawn.z).mName == "minecraft:frog_spawn"
                        && arena.mLevel->isUpdateScheduled(spawn),
                "the frog did not lay frogspawn and schedule its hatch");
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

    void snifferContinuesAfterComponentChange(const std::filesystem::path &directory) {
        Arena arena(directory);
        for (int32_t x = 0; x < 5; ++x) {
            for (int32_t z = 0; z < 5; ++z)
                arena.mLevel->setBlockState(x, 99, z, BlockState("minecraft:dirt"));
        }
        MobActor &sniffer = arena.spawn("minecraft:sniffer", Vector3f(2.5f, 100.0f, 2.5f));
        const auto definition = std::unique_ptr<json::Value>(json::parse("{}"));
        BaseMoveToBlockGoal::Settings move;
        move.mSearchRange = 2;
        move.mGoalRadius = 2.0f;
        SearchAndDigGoal::DigSettings dig;
        dig.mBlocks = {"minecraft:dirt"};
        dig.mMinDigTicks = dig.mMaxDigTicks = 3;
        dig.mDropTick = 2;
        dig.mLootTable = "loot_tables/gameplay/entities/sniffer_seeds.json";
        dig.mDigStarted = std::shared_ptr<json::Value>(json::parse(R"({"event":"on_digging_start","target":"self"})"));
        dig.mFound = std::shared_ptr<json::Value>(json::parse(R"({"event":"on_item_found","target":"self"})"));
        sniffer.addComponentGroup("pushable");
        GoalSelector selector;
        selector.addGoal(5, std::make_unique<SearchAndDigGoal>(move, dig, *definition));
        selector.tick(arena.mOwner, sniffer);
        require(sniffer.getFlags().get(ActorFlag::Digging)
                        && sniffer.getComponent("minecraft:pushable_by_entity") == nullptr,
                "a sniffer did not start digging");

        GoalSelector rebuilt;
        rebuilt.addGoal(5, std::make_unique<SearchAndDigGoal>(move, dig, *definition));
        selector.rebuild(arena.mOwner, sniffer, std::move(rebuilt));
        selector.tick(arena.mOwner, sniffer);
        require(sniffer.getComponent("minecraft:behavior.timer_flag_3") != nullptr,
                "rebuilding the goals reset the sniffer's dig progress");
        selector.tick(arena.mOwner, sniffer);
        require(!sniffer.getFlags().get(ActorFlag::Digging), "a sniffer kept digging after its timer ended");
    }

    void mobKnockbackLift(const std::filesystem::path &directory) {
        Arena arena(directory);
        MobActor &zombie = arena.spawn("minecraft:zombie", Vector3f(0.5f, 100.0f, 0.5f));
        zombie.setMotion(Vector3f(0.0f, 0.0f, 0.0f));
        zombie.knockBack(1.0f, 0.0f, 0.4f, 1.0f);
        require(closeTo(zombie.getMotion().y, 0.48f), "a mob was not lifted by 1.2 times the power");
        require(closeTo(zombie.getMotion().x, 0.4f), "the horizontal push changed");
    }

    void entitySpawnCountdownFollowsTheActor(const std::filesystem::path &directory) {
        const auto packRoot = directory / "spawner-pack";
        std::filesystem::create_directories(packRoot / "entities");
        std::ofstream(packRoot / "entities" / "spawner.json") << R"({
            "minecraft:entity": {
                "description": {"identifier": "test:spawner"},
                "component_groups": {
                    "active": {"minecraft:spawn_entity": {"entities": [
                        {"spawn_entity": "chicken", "spawn_event": "test:emerged",
                         "min_wait_time": 0.15, "max_wait_time": 0.15, "single_use": true},
                        {"spawn_item": "egg", "spawn_item_event": "test:blocked", "single_use": true,
                         "min_wait_time": 0.1, "max_wait_time": 0.1,
                         "filters": {"test": "is_family", "value": "missing_family"}},
                        {"spawn_item": "egg", "spawn_item_event": "test:dropped", "single_use": true,
                         "min_wait_time": 0.1, "max_wait_time": 0.1}
                    ]}},
                    "replacement": {"minecraft:spawn_entity": {"entities": {
                        "min_wait_time": 0.15, "max_wait_time": 0.15
                    }}}
                },
                "events": {
                    "test:blocked": {"add": {"component_groups": ["blocked_mark"]}},
                    "test:dropped": {"add": {"component_groups": ["dropped_mark"]}}
                }
            }
        })";
        {
            Arena arena(directory);
            BehaviorPack pack;
            pack.mPath = packRoot.string();
            EntityDefinitions::loadPacks({pack});
            require(EntityDefinitions::find("test:spawner") != nullptr, "the spawner test pack did not load");
            auto &owner = arena.mOwner;
            Level &level = *arena.mLevel;
            CowActor cow(501, "test:spawner");
            cow.getAttributes() = ActorAttributes::createActorDefaults();
            cow.setPosition(Vector3f(2.5f, 100.0f, 2.5f));
            cow.moveToLevel(level);
            cow.tick(owner);
            require(!cow.getLevelEntity().all_of<MobEntitySpawnerComponent>(),
                    "a mob without an active spawner allocated countdown state");
            cow.setDimension(DimensionType::Nether);
            cow.setDimension(DimensionType::Overworld);
            cow.addComponentGroup("active");

            const auto timers = [](const MobActor &mob) {
                const Tag saved = mob.saveNbt();
                const Tag *value = saved.get("SpawnEntityTimers");
                return value == nullptr ? std::vector<int32_t>{} : value->asIntArray();
            };
            cow.tick(owner);
            require(timers(cow) == std::vector<int32_t>{2, 1, 1}, "the detached countdown did not start");
            cow.tick(owner);
            require(timers(cow) == std::vector<int32_t>{2, 1, 1}, "the detached countdown advanced twice in one tick");
            cow.moveToLevel(level);

            {
                CowActor restored(502, "test:spawner");
                restored.getAttributes() = ActorAttributes::createActorDefaults();
                restored.loadNbt(cow.saveNbt());
                require(timers(restored) == std::vector<int32_t>{2, 1, 1},
                        "a load did not preserve the timers before its first tick");
                restored.moveToLevel(level);
                restored.tick(owner);
                require(timers(restored) == std::vector<int32_t>{1, 0, 0},
                        "the first tick discarded the saved countdowns");
            }

            const auto state = cow.getLevelEntity().get<MobEntitySpawnerComponent>().mState;
            {
                Level temporary("entity-spawner-transfer", 1);
                temporary.setWorldId(level.getWorldId());
                cow.moveToLevel(temporary);
                ServerTickProbe::advance(owner);
                cow.tick(owner);
                require(cow.getLevelEntity().get<MobEntitySpawnerComponent>().mState == state
                                && timers(cow) == std::vector<int32_t>{1, 0, 0},
                        "a level transfer restarted or relocated the live countdowns");
            }
            require(!cow.getLevelEntity(), "level teardown left the spawner attached");
            cow.moveToLevel(level);
            ServerTickProbe::advance(owner);
            cow.tick(owner);
            require(timers(cow) == std::vector<int32_t>{0, -1, -1}
                            && cow.hasComponentGroup("dropped_mark") && !cow.hasComponentGroup("blocked_mark"),
                    "the due item timers did not apply their filters and single-use rules");

            Level destination("entity-spawner-callback", 1);
            destination.setWorldId(level.getWorldId());
            auto &spawnSignal = owner.getEventBus().before().mActorSpawn;
            const uint32_t subscription = spawnSignal.subscribe([&](ActorSpawnBeforeEvent &) { cow.moveToLevel(destination); });
            ServerTickProbe::advance(owner);
            cow.tick(owner);
            spawnSignal.unsubscribe(subscription);
            require(cow.getLevelEntity().registry() == &destination.getActorRegistry()
                            && cow.getLevelEntity().get<MobEntitySpawnerComponent>().mState == state
                            && timers(cow) == std::vector<int32_t>{-1, -1, -1},
                    "a spawn callback changed the destination countdown or single-use state");
            int32_t children = 0;
            for (const auto &entry: owner.getActors()) {
                const auto *child = dynamic_cast<const MobActor *>(entry.second.get());
                if (child == nullptr || child->getTypeId() != "minecraft:chicken")
                    continue;

                require(child->getSpawnEvent() == "test:emerged", "the compiled child event changed");
                ++children;
            }
            require(children == 1, "the spawner did not create exactly one chicken");

            cow.addComponentGroup("replacement");
            cow.tick(owner);
            require(timers(cow) == std::vector<int32_t>{2},
                    "a singleton replacement did not restart timers in the same tick");
            cow.removeComponentGroup("replacement");
            cow.removeComponentGroup("active");
            cow.tick(owner);
            require(timers(cow).empty(), "removing the effective component kept active timers in the save");
        }

        EntityDefinitions::loadPacks({});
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
        axolotlPlaysDeadAfterAllowedDamage(directory);
        frogCroaksOnLand(directory);
        turtleLaysOnSand(directory);
        frogBreedingEnablesEggLaying(directory);
        frogLaysOverSourceWater(directory);
        frogspawnHatches(directory);
        effectImmunity(directory);
        blockClimber(directory);
        drownedKnockback(directory);
        mobKnockbackLift(directory);
        snifferContinuesAfterComponentChange(directory);
        breedablePackRules(directory);
        entitySpawnCountdownFollowsTheActor(directory);
        std::cout << "mob component checks passed\n";
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        result = 1;
    }
    EntityDefinitions::loadPacks({});
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
