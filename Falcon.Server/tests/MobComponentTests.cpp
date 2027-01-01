#include "Network/ServerNetworkHandler.h"
#include "Scripting/BehaviorPackManager.h"
#include "Server/Commands/ScriptCommandOrigin.h"
#include "Server/Commands/SummonCommand.h"
#include "Server/PropertiesSettings.h"
#include "Server/ServerPaths.h"
#include "World/Actor/AI/Goal/BreedGoal.h"
#include "World/Actor/AI/Goal/EatCarriedItemGoal.h"
#include "World/Actor/AI/Goal/DefendTrustedTargetGoal.h"
#include "World/Actor/AI/Goal/EatMobGoal.h"
#include "World/Actor/AI/Goal/FindUnderwaterTreasureGoal.h"
#include "World/Actor/AI/Goal/GiveItemsGoal.h"
#include "World/Actor/AI/Goal/LayEggGoal.h"
#include "World/Actor/AI/Goal/MoveToLandGoal.h"
#include "World/Actor/AI/Goal/NapGoal.h"
#include "World/Actor/AI/Goal/PickupItemsGoal.h"
#include "World/Actor/AI/Goal/PlayDeadGoal.h"
#include "World/Actor/AI/Goal/RaidGardenGoal.h"
#include "World/Actor/AI/Goal/RandomLookAroundAndSitGoal.h"
#include "World/Actor/AI/Goal/RandomPoseGoal.h"
#include "World/Actor/AI/Goal/RandomSwimGoal.h"
#include "World/Actor/AI/Goal/ScaredGoal.h"
#include "World/Actor/AI/Goal/SnackGoal.h"
#include "World/Actor/AI/Goal/RollGoal.h"
#include "World/Actor/AI/Goal/StalkAndPounceGoal.h"
#include "World/Actor/AI/Goal/SneezeGoal.h"
#include "World/Actor/AI/Goal/SwimUpForBreathGoal.h"
#include "World/Actor/AI/Goal/SwimWithEntityGoal.h"
#include "World/Actor/AI/Goal/TimerFlagGoal.h"
#include "Scripting/Binding/ScriptActorActions.h"
#include "World/Actor/AI/Navigation/PathFinder.h"
#include "World/Actor/AI/Navigation/PathFollower.h"
#include "World/Actor/Component/AreaAttackComponent.h"
#include "World/Actor/Component/ExplodeComponent.h"
#include "World/Actor/Component/GoalSelectorComponent.h"
#include "World/Actor/Component/SpawnActorComponent.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Definition/EntityFilter.h"
#include "World/Actor/Definition/KnockbackRules.h"
#include "World/Actor/Misc/ExperienceOrbActor.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/Mob/Hostile/AbstractSlimeActor.h"
#include "World/Actor/Mob/Component/MobShareables.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Mob/Neutral/DolphinActor.h"
#include "World/Actor/Mob/Passive/AllayActor.h"
#include "World/Actor/Mob/Passive/FoxActor.h"
#include "World/Actor/Mob/Passive/CowActor.h"
#include "World/Actor/AI/Goal/SearchAndDigGoal.h"
#include "World/Actor/Movement/ActorMovementSystem.h"
#include "World/Actor/Movement/Systems/BlockClimberSystem.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/MobEffect.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/FrogSpawnBlock.h"
#include "World/Level/Block/Actor/JukeboxBlockActor.h"
#include "World/Level/Block/Actor/ChestBlockActor.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"
#include "World/Level/Vibration/GameEvent.h"
#include "Core/Event/EventBus.h"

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
#include <vector>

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
            mLevel->setSpawnPosition(Vector3i(500, 64, 500));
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

    void lightningSwitchesMooshroomsOnce(const std::filesystem::path &directory) {
        Arena arena(directory);
        const Vector3f at(0.5f, 100.0f, 0.5f);
        MobActor &near = arena.spawn("minecraft:mooshroom", at);
        MobActor &far = arena.spawn("minecraft:mooshroom", Vector3f(10.5f, 100.0f, 0.5f));
        const float health = near.getHealth();

        ScriptCommandOrigin origin(*arena.mLevel, nullptr);
        SummonCommand summon(arena.mOwner);
        require(summon.execute(origin, {"lightning_bolt", "0.5", "100", "0.5"}), "could not summon lightning");
        near.startDefinition(arena.mOwner);
        require(near.getVariant() == 1 && near.hasComponentGroup("minecraft:mooshroom_brown"),
                "summoned lightning did not turn the red mooshroom brown");
        require(near.getHealth() == health, "the mooshroom took direct damage from the bolt");
        require(far.getVariant() == 0, "a distant mooshroom changed colour");

        arena.mOwner.strikeLightning(*arena.mLevel, at);
        require(near.getVariant() == 0 && !near.hasComponentGroup("minecraft:mooshroom_brown"),
                "a second strike did not turn the brown mooshroom red");

        auto &spawns = arena.mOwner.getEventBus().before().mActorSpawn;
        const auto subscription = spawns.subscribe([](ActorSpawnBeforeEvent &event) { event.cancel(); });
        arena.mOwner.strikeLightning(*arena.mLevel, at);
        spawns.unsubscribe(subscription);
        require(near.getVariant() == 0 && near.getHealth() == health, "a cancelled bolt still struck the mooshroom");
    }

    void allayCollectsAndReturnsMatchingItems(const std::filesystem::path &directory) {
        Arena arena(directory);
        const NetworkIdentifier id("allay-owner", 9001);
        ServerPlayer &player = arena.mOwner.getPlayers().try_emplace(id, id, 9001).first->second;
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(*arena.mLevel);
        player.setPosition(Vector3f(3.5f, 100.0f, 2.5f));
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.getInventoryManager().attach(&player, &arena.mOwner);
        player.getInventory().setItemInHand(arena.mOwner.createItemStack("minecraft:apple", 2));

        MobActor &allay = arena.spawn("minecraft:allay", Vector3f(2.5f, 100.0f, 2.5f));
        allay.startDefinition(arena.mOwner);
        arena.mLevel->getGameRules().setFromString("mobgriefing", "false");
        require(allay.onInteract(arena.mOwner, player), "the allay did not accept the reference item");
        require(allay.isOwnedBy(player) && player.getInventory().getItemInHand().mCount == 1,
                "the allay did not remember its owner or took an incorrect count");

        PickupItemsGoal pickup(0.6f, 32.0f, 2.2f, 0, false, nullptr, nullptr, true);
        arena.mLevel->getGameRules().setFromString("mobgriefing", "true");
        ItemActor *other = arena.mOwner.dropItem(*arena.mLevel, allay.getPosition(),
                                                arena.mOwner.createItemStack("minecraft:carrot", 1), {}, 0);
        require(other != nullptr && !pickup.canUse(arena.mOwner, allay), "the allay chose a different item type");
        arena.mLevel->getGameRules().setFromString("mobgriefing", "false");
        ItemActor *matches = arena.mOwner.dropItem(*arena.mLevel, allay.getPosition(),
                                                  arena.mOwner.createItemStack("minecraft:apple", 4), {}, 0);
        require(matches != nullptr && !pickup.canUse(arena.mOwner, allay), "the allay ignored mobGriefing");
        arena.mLevel->getGameRules().setFromString("mobgriefing", "true");
        require(pickup.canUse(arena.mOwner, allay), "the allay ignored matching apples");
        pickup.start(arena.mOwner, allay);
        arena.mLevel->getGameRules().setFromString("mobgriefing", "false");
        require(!pickup.canContinueToUse(arena.mOwner, allay), "the allay kept pursuing a forbidden pickup");
        pickup.tick(arena.mOwner, allay);
        require(!matches->isRemoved() && matches->getItem().mCount == 4
                        && allay.getEquipment().getInventoryItem(0).isAir(),
                "the allay collected apples after mobGriefing was turned off");
        pickup.stop(arena.mOwner, allay);
        arena.mLevel->getGameRules().setFromString("mobgriefing", "true");
        require(pickup.canUse(arena.mOwner, allay), "the allay did not resume collecting apples");
        pickup.start(arena.mOwner, allay);
        pickup.tick(arena.mOwner, allay);
        require(allay.getEquipment().getInventoryItem(0).mCount == 4 && !other->isRemoved(),
                "the allay did not preserve the collected count or picked up the wrong item");

        const auto trigger = std::shared_ptr<json::Value>(json::parse(R"([{"event":"pickup_item_delay"}])"));
        GiveItemsGoal delivery(0.8f, 3.0f, 0.2f, 1.5f, "item_thrown", trigger);
        require(delivery.canUse(arena.mOwner, allay), "the allay did not find its owner with items to deliver");
        delivery.start(arena.mOwner, allay);
        delivery.tick(arena.mOwner, allay);
        require(allay.getEquipment().getInventoryItem(0).isAir()
                        && allay.getEquipment().getSlot(MobEquipment::MAINHAND).mCount == 1,
                "the allay failed to deliver the collected items or lost its reference item");
        require(allay.getComponent("minecraft:behavior.pickup_items") == nullptr,
                "the allay did not start its pickup delay after throwing");

        auto &listener = static_cast<AllayActor &>(allay);
        const Tag withoutPreference = listener.saveNbt();
        const Vector3i note(1, 100, 2);
        arena.mLevel->setBlockState(note.x, note.y, note.z, BlockState("minecraft:noteblock"));
        arena.mLevel->postGameEvent(GameEvents::NOTE_BLOCK_PLAY, Vector3f(1.5f, 100.5f, 2.5f));
        require(listener.getFavoriteNoteBlock(arena.mOwner) == note, "the allay ignored a nearby note block");
        allay.getEquipment().setInventoryItem(0, arena.mOwner.createItemStack("minecraft:apple", 3));
        GiveItemsGoal noteDelivery(0.8f, 3.0f, 0.2f, 1.5f, "item_thrown", trigger, true);
        require(noteDelivery.canUse(arena.mOwner, allay) && !delivery.canUse(arena.mOwner, allay),
                "the allay did not switch delivery from the owner to the note block");
        noteDelivery.start(arena.mOwner, allay);
        noteDelivery.tick(arena.mOwner, allay);
        require(allay.getEquipment().getInventoryItem(0).isAir(), "the allay did not deliver to the note block");

        Tag preference = listener.saveNbt();
        listener.loadNbt(withoutPreference);
        require(!listener.getFavoriteNoteBlock(arena.mOwner).has_value(), "an old save retained the previous preference");
        listener.loadNbt(preference);
        require(listener.getFavoriteNoteBlock(arena.mOwner) == note, "the note block preference was lost on reload");
        arena.mLevel->setBlockState(note.x, note.y, note.z, BlockState("minecraft:air"));
        require(!listener.getFavoriteNoteBlock(arena.mOwner).has_value(), "a broken note block remained favored");

        arena.mLevel->setBlockState(note.x, note.y, note.z, BlockState("minecraft:noteblock"));
        preference.putLong("FalconFavoriteNoteBlockTicks", 2);
        listener.loadNbt(preference);
        listener.tick(arena.mOwner);
        require(listener.getFavoriteNoteBlock(arena.mOwner) == note, "the reloaded preference expired too early");
        listener.tick(arena.mOwner);
        require(!listener.getFavoriteNoteBlock(arena.mOwner).has_value(), "the reloaded preference did not expire");

        player.getInventory().setItemInHand(ItemStack::air());
        require(allay.onInteract(arena.mOwner, player) && !allay.isOwnedBy(player)
                        && player.getInventory().getItemInHand().mCount == 1
                        && allay.getEquipment().getSlot(MobEquipment::MAINHAND).isAir(),
                "the allay did not return its reference item and release its owner");
    }

    void dancingAllaysDuplicateOnce(const std::filesystem::path &directory) {
        Arena arena(directory);
        const NetworkIdentifier id("allay-dancer", 9003);
        ServerPlayer &player = arena.mOwner.getPlayers().try_emplace(id, id, 9003).first->second;
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(*arena.mLevel);
        player.setPosition(Vector3f(3.5f, 100.0f, 2.5f));
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.getInventoryManager().attach(&player, &arena.mOwner);
        player.getInventory().setItemInHand(arena.mOwner.createItemStack("minecraft:amethyst_shard", 3));

        MobActor &allay = arena.spawn("minecraft:allay", Vector3f(2.5f, 100.0f, 2.5f));
        const Vector3i position(4, 100, 2);
        arena.mLevel->setBlockState(position.x, position.y, position.z, BlockState("minecraft:jukebox"));
        auto &jukebox = arena.mLevel->getBlockActors().getOrCreate<JukeboxBlockActor>(position);
        jukebox.setRecord(arena.mOwner.createItemStack("minecraft:music_disc_cat", 1), true);

        const size_t initialActors = arena.mOwner.getActors().size();
        require(allay.onInteract(arena.mOwner, player) && arena.mOwner.getActors().size() == initialActors + 1
                        && player.getInventory().getItemInHand().mCount == 2,
                "the allay did not duplicate and take one amethyst shard");
        std::vector<AllayActor *> dancers;
        for (auto &entry: arena.mOwner.getActors()) {
            if (auto *dancer = dynamic_cast<AllayActor *>(entry.second.get()))
                dancers.push_back(dancer);
        }
        for (AllayActor *dancer: dancers) {
            const Tag saved = dancer->saveNbt();
            require(saved.getInt("AllayDuplicationCooldown", 0) == 6000, "an allay failed to save its cooldown");
            dancer->loadNbt(saved);
            require(dancer->onInteract(arena.mOwner, player), "an allay ignored the cooldown interaction");
        }
        require(arena.mOwner.getActors().size() == initialActors + 1 && player.getInventory().getItemInHand().mCount == 2,
                "an allay duplicated again during its saved cooldown");
    }

    void dolphinSurfacesForBreath(const std::filesystem::path &directory) {
        Arena arena(directory);
        for (int32_t x = 0; x < 3; ++x) {
            for (int32_t z = 0; z < 3; ++z) {
                for (int32_t y = 100; y < 104; ++y)
                    arena.mLevel->setBlockState(x, y, z, BlockState("minecraft:water"));
            }
        }
        MobActor &dolphin = arena.spawn("minecraft:dolphin", Vector3f(1.5f, 100.0f, 1.5f));
        dolphin.getNavigation().setOptions(PathOptions::read(dolphin));
        SwimUpForBreathGoal goal(1.4f, 4, 16, LiquidMaterial::Water);
        require(!goal.canUse(arena.mOwner, dolphin), "a dolphin with full supply tried to surface");
        dolphin.setAirSupply(150);
        require(!goal.canUse(arena.mOwner, dolphin), "the shallow-water breathing threshold should be exclusive");
        dolphin.setAirSupply(149);
        require(goal.canUse(arena.mOwner, dolphin), "a submerged dolphin with low air did not try to surface");
        goal.start(arena.mOwner, dolphin);
        PathFinder::tryReserveSearch(-1);
        dolphin.getNavigation().tick(arena.mOwner, dolphin);
        require(dolphin.getNavigation().getPath() != nullptr, "a dolphin found no path toward open air");
        dolphin.setAirSupply(dolphin.getMaxAirSupply());
        require(!goal.canContinueToUse(arena.mOwner, dolphin), "a dolphin with refilled air kept trying to surface");
    }

    void dolphinBreachesAtAnOpenSurface(const std::filesystem::path &directory) {
        Arena arena(directory);
        for (int32_t x = 1; x <= 3; ++x) {
            for (int32_t z = 1; z <= 3; ++z) {
                for (int32_t y = 100; y <= 102; ++y)
                    arena.mLevel->setBlockState(x, y, z, BlockState("minecraft:water"));
                arena.mLevel->setBlockState(x, 103, z, BlockState("minecraft:stone"));
            }
        }
        MobActor &dolphin = arena.spawn("minecraft:dolphin", Vector3f(2.5f, 100.0f, 2.5f));
        dolphin.startDefinition(arena.mOwner);
        dolphin.getNavigation().setOptions(PathOptions::read(dolphin));
        require(dolphin.getNavigation().getOptions().mCanBreach, "dolphin navigation does not allow breaching");
        RandomSwimGoal goal(1.0f, 1, 0, 1, 40);
        require(!goal.canUse(arena.mOwner, dolphin), "a dolphin tried to breach through a solid ceiling");
        for (int32_t x = 1; x <= 3; ++x) {
            for (int32_t z = 1; z <= 3; ++z)
                arena.mLevel->setBlockState(x, 103, z, BlockState("minecraft:air"));
        }
        require(goal.canUse(arena.mOwner, dolphin), "a dolphin did not find the surface from deep water");
        goal.start(arena.mOwner, dolphin);
        PathFinder::tryReserveSearch(-1);
        dolphin.getNavigation().tick(arena.mOwner, dolphin);
        require(dolphin.getNavigation().getPath() != nullptr, "the dolphin found no path to the breach point");
        goal.stop(arena.mOwner, dolphin);
        require(!goal.canUse(arena.mOwner, dolphin), "the dolphin ignored the breach cooldown");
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

    void dolphinFollowsSwimmers(const std::filesystem::path &directory) {
        Arena arena(directory);
        for (int32_t x = 1; x <= 6; ++x)
            arena.mLevel->setBlockState(x, 100, 2, BlockState("minecraft:water"));
        MobActor &dolphin = arena.spawn("minecraft:dolphin", Vector3f(2.5f, 100.0f, 2.5f));
        MobActor &companion = arena.spawn("minecraft:cod", Vector3f(8.5f, 100.0f, 2.5f));
        SwimWithEntityGoal::Settings settings;
        settings.mSuccessRate = 1.0f;
        settings.mChanceToStop = 1.0f;
        settings.mCheckInterval = 1;
        settings.mStopDistance = 1.0f;
        SwimWithEntityGoal goal(std::move(settings));
        require(!goal.canUse(arena.mOwner, dolphin), "a dolphin selected a dry companion");
        companion.setPosition(Vector3f(6.5f, 100.0f, 2.5f));
        require(goal.canUse(arena.mOwner, dolphin), "a dolphin did not select a wet companion");
        goal.start(arena.mOwner, dolphin);
        goal.tick(arena.mOwner, dolphin);
        require(!dolphin.getNavigation().isDone(), "a dolphin did not navigate toward its companion");
        companion.setPosition(Vector3f(8.5f, 100.0f, 2.5f));
        goal.tick(arena.mOwner, dolphin);
        require(!goal.canContinueToUse(arena.mOwner, dolphin), "a dolphin kept following an invalid companion");
    }

    void dolphinGuidesToNearbyTreasure(const std::filesystem::path &directory) {
        Arena arena(directory);
        for (int32_t x = 2; x <= 10; ++x)
            arena.mLevel->setBlockState(x, 100, 2, BlockState("minecraft:water"));
        const Vector3i treasure(10, 100, 2);
        arena.mLevel->getBlockActors().getOrCreate<ChestBlockActor>(treasure)
                .setLootTable("loot_tables/chests/shipwrecktreasure.json", 17);

        const NetworkIdentifier id("dolphin-feeder", 9002);
        ServerPlayer &player = arena.mOwner.getPlayers().try_emplace(id, id, 9002).first->second;
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(*arena.mLevel);
        player.setPosition(Vector3f(3.5f, 100.0f, 2.5f));
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.getInventoryManager().attach(&player, &arena.mOwner);
        player.getInventory().setItemInHand(arena.mOwner.createItemStack("minecraft:salmon", 2));

        DolphinActor *adult = dynamic_cast<DolphinActor *>(arena.mOwner.spawnActor(
                *arena.mLevel, "minecraft:dolphin", Vector3f(2.5f, 100.0f, 2.5f), [](ServerActor &actor) {
                    auto &dolphin = static_cast<DolphinActor &>(actor);
                    // an empty event rolls the age on the first tick, when a baby can eat salmon to grow
                    dolphin.setSpawnEvent("ageable_grow_up");
                    dolphin.addComponentGroup("dolphin_swimming_navigation");
                }));
        require(adult != nullptr, "the adult dolphin did not spawn");
        adult->startDefinition(arena.mOwner);
        require(adult->hasComponentGroup("dolphin_adult"), "the dolphin did not grow up");
        FindUnderwaterTreasureGoal goal(0.2f, 30, 50.0f);
        require(!goal.canUse(arena.mOwner, *adult), "the dolphin searched before it received fish");
        require(adult->onInteract(arena.mOwner, player) && player.getInventory().getItemInHand().mCount == 1,
                "the dolphin did not accept raw salmon");
        require(goal.canUse(arena.mOwner, *adult), "feeding did not start the treasure search");
        goal.start(arena.mOwner, *adult);
        goal.tick(arena.mOwner, *adult);
        require(!adult->getNavigation().isDone(), "the dolphin did not start swimming toward the chest");
        adult->setPosition(Vector3f(9.5f, 100.0f, 2.5f));
        for (int index = 0; index < 10; ++index)
            goal.tick(arena.mOwner, *adult);
        require(!goal.canContinueToUse(arena.mOwner, *adult), "the dolphin kept guiding after reaching the chest");
        const int32_t cooldown = adult->saveNbt().getInt("BribeTime", 0);
        require(cooldown > 0 && !adult->onInteract(arena.mOwner, player),
                "reaching the chest cancelled the feeding cooldown");
        for (int32_t tick = 1; tick < cooldown; ++tick)
            adult->tick(arena.mOwner);
        require(!adult->onInteract(arena.mOwner, player) && player.getInventory().getItemInHand().mCount == 1,
                "the dolphin took another fish before the cooldown expired");
        adult->tick(arena.mOwner);
        require(adult->onInteract(arena.mOwner, player) && player.getInventory().getItemInHand().isAir()
                        && adult->getFlags().get(ActorFlag::Bribed),
                "the dolphin refused a new search after the cooldown expired");
    }

    void foxCarriesItemsAndEatsFood(const std::filesystem::path &directory) {
        Arena arena(directory);
        MobActor &fox = arena.spawn("minecraft:fox", Vector3f(2.5f, 100.0f, 2.5f));
        fox.setOnGround(true);
        const ItemStack cobblestone = arena.mOwner.createItemStack("minecraft:cobblestone", 1);
        require(MobShareables::wants(arena.mOwner, fox, cobblestone)
                        && MobShareables::take(arena.mOwner, fox, cobblestone),
                "the fox ignored an unlisted item while its mouth was free");
        EatCarriedItemGoal immediate(0);
        require(!immediate.canUse(arena.mOwner, fox), "the fox treated cobblestone as food");

        const ItemStack food = arena.mOwner.createItemStack("minecraft:glow_berries", 1);
        require(MobShareables::wants(arena.mOwner, fox, food) && MobShareables::take(arena.mOwner, fox, food),
                "the fox did not replace an unlisted item with preferred food");
        EatCarriedItemGoal delayed(20);
        require(!delayed.canUse(arena.mOwner, fox), "the fox ate before its delay elapsed");
        require(immediate.canUse(arena.mOwner, fox), "the fox did not recognize the food it carried");
        immediate.start(arena.mOwner, fox);
        require(fox.getEquipment().getSlot(MobEquipment::MAINHAND).isAir(), "eating did not free the fox's mouth");
    }

    void camelResumesSittingAfterReload(const std::filesystem::path &directory) {
        Arena arena(directory);
        MobActor &camel = arena.spawn("minecraft:camel", Vector3f(2.5f, 100.0f, 2.5f));
        camel.startDefinition(arena.mOwner);
        camel.setOnGround(true);
        RandomLookAroundAndSitGoal::Settings settings;
        settings.mProbability = 1.0f;
        settings.mCooldown = 20;
        settings.mResumeSitting = true;
        settings.mMinLookCount = settings.mMaxLookCount = 1;
        settings.mMinLookTime = settings.mMaxLookTime = 2;
        RandomLookAroundAndSitGoal sit(settings);
        require(sit.canUse(arena.mOwner, camel), "the camel could not sit when idle on land");
        sit.start(arena.mOwner, camel);
        require(camel.getFlags().get(ActorFlag::Sitting), "the camel had no sitting pose");
        const Tag saved = camel.saveNbt();
        sit.tick(arena.mOwner, camel);
        require(sit.canContinueToUse(arena.mOwner, camel), "the camel stood up on the first look tick");
        sit.tick(arena.mOwner, camel);
        require(!sit.canContinueToUse(arena.mOwner, camel), "the camel sat beyond the configured duration");
        sit.stop(arena.mOwner, camel);
        require(!camel.getFlags().get(ActorFlag::Sitting) && !sit.canUse(arena.mOwner, camel),
                "the camel lost its cooldown or remained seated after stopping");

        camel.loadNbt(saved);
        require(camel.getFlags().get(ActorFlag::Sitting) && !camel.isSitting() && sit.canUse(arena.mOwner, camel),
                "the camel did not resume its idle sitting pose after loading");
    }

    void foxPouncesAfterStalking(const std::filesystem::path &directory) {
        Arena arena(directory);
        MobActor &fox = arena.spawn("minecraft:fox", Vector3f(2.5f, 100.0f, 2.5f));
        MobActor &chicken = arena.spawn("minecraft:chicken", Vector3f(6.5f, 100.0f, 2.5f));
        fox.setOnGround(true);
        fox.setTarget(arena.mOwner, chicken.getRuntimeId());
        StalkAndPounceGoal::Settings settings;
        settings.mSpeed = 0.3f;
        settings.mInterestTicks = 2;
        StalkAndPounceGoal goal(settings);
        require(goal.canUse(arena.mOwner, fox), "the fox ignored prey within stalking range");
        goal.start(arena.mOwner, fox);
        require(fox.getFlags().get(ActorFlag::Stalking), "the fox did not start stalking");
        goal.tick(arena.mOwner, fox);
        require(fox.getFlags().get(ActorFlag::Interested) && fox.isOnGround(), "the fox skipped its windup");
        goal.tick(arena.mOwner, fox);
        require(!fox.getFlags().get(ActorFlag::Interested) && !fox.isOnGround() && fox.getMotion().y > 0.0f,
                "the fox did not leap after the configured delay");
        fox.setPosition(Vector3f(5.5f, 100.0f, 2.5f));
        fox.setOnGround(true);
        const float health = chicken.getHealth();
        goal.tick(arena.mOwner, fox);
        require(chicken.getHealth() < health && !goal.canContinueToUse(arena.mOwner, fox),
                "the fox did not deal damage and finish when it reached its prey");
    }

    void foxNapsWhenSafe(const std::filesystem::path &directory) {
        Arena arena(directory);
        MobActor &fox = arena.spawn("minecraft:fox", Vector3f(2.5f, 100.0f, 2.5f));
        arena.spawn("minecraft:fox", Vector3f(3.5f, 100.0f, 2.5f));
        fox.setOnGround(true);
        NapGoal::Settings settings;
        settings.mMinCooldown = settings.mMaxCooldown = 20;
        settings.mConditions = json::parse(R"({"test":"on_ground","subject":"self","value":true})");
        settings.mWakeExceptions = json::parse(R"({"test":"is_family","subject":"other","value":"fox"})");
        NapGoal nap(settings);
        require(nap.canUse(arena.mOwner, fox), "a nearby fox prevented an otherwise safe nap");
        nap.start(arena.mOwner, fox);
        require(fox.getFlags().get(ActorFlag::Sleeping), "the fox did not set its sleeping pose");
        fox.setOnGround(false);
        require(!nap.canContinueToUse(arena.mOwner, fox), "the fox did not wake when the nap conditions changed");
        nap.stop(arena.mOwner, fox);
        fox.setOnGround(true);
        require(!fox.getFlags().get(ActorFlag::Sleeping) && !nap.canUse(arena.mOwner, fox),
                "the fox remained asleep or ignored its nap cooldown");
    }

    void foxDefendsItsTrustedFeeder(const std::filesystem::path &directory) {
        Arena arena(directory);
        const NetworkIdentifier id("fox-feeder", 9004);
        ServerPlayer &player = arena.mOwner.getPlayers().try_emplace(id, id, 9004).first->second;
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(*arena.mLevel);
        player.setPosition(Vector3f(3.5f, 100.0f, 2.5f));
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.getInventoryManager().attach(&player, &arena.mOwner);
        player.getInventory().setItemInHand(arena.mOwner.createItemStack("minecraft:sweet_berries", 1));

        auto *parent = dynamic_cast<FoxActor *>(arena.mOwner.spawnActor(
                *arena.mLevel, "minecraft:fox", Vector3f(2.5f, 100.0f, 2.5f), [](ServerActor &actor) {
                    auto &fox = static_cast<FoxActor &>(actor);
                    fox.setSpawnEvent("minecraft:ageable_grow_up");
                }));
        require(parent != nullptr, "the parent fox did not spawn");
        parent->startDefinition(arena.mOwner);
        require(parent->onInteract(arena.mOwner, player) && parent->isInLove(),
                "the parent fox did not record the player who fed it");
        auto &child = static_cast<FoxActor &>(arena.spawn("minecraft:fox", Vector3f(2.5f, 100.0f, 2.5f)));
        child.inheritTrust(*parent, nullptr);
        const Tag saved = child.saveNbt();
        child.loadNbt(saved);
        require(child.trusts(player) && saved.getInt("TrustedPlayersAmount", 0) == 1,
                "the fox did not keep its parent's feeder after a save and reload");

        MobActor &attacker = arena.spawn("minecraft:zombie", Vector3f(5.5f, 100.0f, 2.5f));
        player.recordHurtBy(attacker.getRuntimeId(), 1);
        DefendTrustedTargetGoal defense(25.0f, false, "mad", nullptr);
        require(defense.canUse(arena.mOwner, child), "the fox ignored an attack on its trusted player");
        defense.start(arena.mOwner, child);
        require(child.getTarget(arena.mOwner) == &attacker, "the fox did not target the attacker's actor");
    }

    void pandaSneezeStartlesNearbyPandas(const std::filesystem::path &directory) {
        Arena arena(directory);
        MobActor &sneezing = arena.spawn("minecraft:panda", Vector3f(2.5f, 100.0f, 2.5f));
        MobActor &nearby = arena.spawn("minecraft:panda", Vector3f(5.5f, 100.0f, 2.5f));
        sneezing.setOnGround(true);
        nearby.setOnGround(true);
        SneezeGoal::Settings settings;
        settings.mProbability = 1.0f;
        settings.mLootTable = "loot_tables/entities/panda_sneeze.json";
        settings.mPrepareTicks = 2;
        settings.mCooldown = 20;
        settings.mRadius = 10.0f;
        NearestAttackableTargetGoal::Entry affected;
        affected.mFilters = json::parse(R"({"test":"is_family","subject":"other","value":"panda"})");
        settings.mAffected.push_back(std::move(affected));
        SneezeGoal sneeze(std::move(settings));
        require(sneeze.canUse(arena.mOwner, sneezing), "the panda could not prepare a sneeze");
        sneeze.start(arena.mOwner, sneezing);
        sneeze.tick(arena.mOwner, sneezing);
        require(sneezing.getFlags().get(ActorFlag::Sneezing) && arena.mOwner.getItemEntities().empty(),
                "the panda skipped the sneeze preparation");
        sneeze.tick(arena.mOwner, sneezing);
        nearby.getJumpControl().tick(arena.mOwner, nearby);
        require(nearby.isJumping() && arena.mOwner.getItemEntities().size() == 1,
                "the sneeze neither startled the nearby panda nor dropped the guaranteed loot");
        sneeze.stop(arena.mOwner, sneezing);
        require(!sneezing.getFlags().get(ActorFlag::Sneezing) && !sneeze.canUse(arena.mOwner, sneezing),
                "the panda retained its sneeze pose or ignored the cooldown");
    }

    void foxRaidsRipeBerriesWhenGriefingIsAllowed(const std::filesystem::path &directory) {
        Arena arena(directory);
        for (int32_t x = 1; x <= 6; ++x) {
            for (int32_t z = 1; z <= 3; ++z)
                arena.mLevel->setBlockState(x, 99, z, BlockState("minecraft:stone"));
        }
        const char *bushType = "minecraft:sweet_berry_bush";
        BlockState bush(bushType);
        bush.mStates.putInt("growth", 3);
        arena.mLevel->setBlockState(4, 99, 2, BlockState("minecraft:grass_block"));
        arena.mLevel->setBlockState(4, 100, 2, bush);
        MobActor &fox = arena.spawn("minecraft:fox", Vector3f(2.5f, 100.0f, 2.5f));
        fox.setOnGround(true);

        BaseMoveToBlockGoal::Settings move;
        move.mSpeed = 1.0f;
        move.mSearchRange = 6;
        move.mSearchHeight = 2;
        move.mGoalRadius = 0.8f;
        move.mTargetYOffset = 0.0f;
        RaidGardenGoal::Timing timing;
        timing.mInitialDelay = 2;
        RaidGardenGoal raid(move, {bushType}, timing);
        arena.mLevel->getGameRules().setFromString("mobgriefing", "false");
        require(!raid.canUse(arena.mOwner, fox), "the fox ignored the mob griefing rule");
        arena.mLevel->getGameRules().setFromString("mobgriefing", "true");
        require(raid.canUse(arena.mOwner, fox), "the fox did not find the reachable ripe bush");
        raid.start(arena.mOwner, fox);
        fox.setPosition(Vector3f(4.5f, 100.0f, 2.5f));
        raid.tick(arena.mOwner, fox);
        require(arena.mLevel->getBlockState(4, 100, 2).mStates.getInt("growth") == 3,
                "the fox raided the bush before the delay elapsed");
        raid.tick(arena.mOwner, fox);
        const BlockState remaining = arena.mLevel->getBlockState(4, 100, 2);
        require(remaining.mName == bushType && remaining.mStates.getInt("growth") == 1,
                "the fox did not collect the berries and leave a regrowing bush");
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

    void mobsGoForTheNearestItemTheyWant(const std::filesystem::path &directory) {
        Arena arena(directory);
        MobActor &villager = arena.spawn("minecraft:villager_v2", Vector3f(2.5f, 100.0f, 2.5f));
        villager.startDefinition(arena.mOwner);
        // one in twenty spawns as a baby: it wants no item
        villager.addComponentGroup("behavior_non_peasant");
        const auto drop = [&](const char *item, float x) {
            return arena.mOwner.dropItem(*arena.mLevel, Vector3f(x, 100.0f, 2.5f),
                                         arena.mOwner.createItemStack(item, 1), {}, 0);
        };
        const ItemActor *far = drop("minecraft:bread", 6.5f);
        const ItemActor *unwanted = drop("minecraft:cobblestone", 3.0f);
        const ItemActor *near = drop("minecraft:bread", 4.0f);
        const ItemActor *behind = drop("minecraft:bread", 5.0f);
        require(far && unwanted && near && behind, "could not spawn the villager's pickup items");

        PickupItemsGoal pickup(0.6f, 10.0f, 2.0f, 0);
        require(pickup.canUse(arena.mOwner, villager), "the villager ignored the bread");
        pickup.start(arena.mOwner, villager);
        pickup.tick(arena.mOwner, villager);
        require(near->isRemoved() && !far->isRemoved() && !behind->isRemoved() && !unwanted->isRemoved(),
                "the villager did not take the nearest item it wants");
    }

    void mobsStayWithTheGearTheyPickUp(const std::filesystem::path &directory) {
        Arena arena(directory);
        MobActor &zombie = arena.spawn("minecraft:zombie", Vector3f(2.5f, 100.0f, 2.5f));
        zombie.startDefinition(arena.mOwner);
        zombie.setPersistent(false);
        for (int slot = 0; slot < MobEquipment::SLOT_COUNT; ++slot)
            zombie.getEquipment().setSlot(slot, ItemStack::air());
        const ItemActor *sword = arena.mOwner.dropItem(*arena.mLevel, Vector3f(3.0f, 100.0f, 2.5f),
                                                       arena.mOwner.createItemStack("minecraft:diamond_sword", 1), {}, 0);
        require(sword != nullptr, "could not drop a sword for the zombie");

        PickupItemsGoal pickup(0.6f, 10.0f, 2.0f, 0);
        require(pickup.canUse(arena.mOwner, zombie) && !zombie.isPersistent(), "the zombie ignored the sword");
        pickup.start(arena.mOwner, zombie);
        pickup.tick(arena.mOwner, zombie);
        require(!zombie.getEquipment().getSlot(MobEquipment::MAINHAND).isAir(), "the zombie did not take the sword");
        require(zombie.isPersistent(), "a mob holding the gear it picked up can despawn with it");
    }

    void oneWeaponInFourDrops(const std::filesystem::path &directory) {
        Arena arena(directory);
        MobActor &skeleton = arena.spawn("minecraft:skeleton", Vector3f(2.5f, 100.0f, 2.5f));
        const auto drops = [&](bool byPlayer) {
            for (int slot = 0; slot < MobEquipment::SLOT_COUNT; ++slot)
                skeleton.getEquipment().setSlot(slot, ItemStack::air());
            skeleton.getEquipment().setSlot(MobEquipment::MAINHAND, arena.mOwner.createItemStack("minecraft:bow", 1));
            const size_t before = arena.mOwner.getItemEntities().size();
            skeleton.getEquipment().dropOnDeath(arena.mOwner, *arena.mLevel, skeleton, byPlayer, 0);
            return arena.mOwner.getItemEntities().size() - before;
        };
        size_t bows = 0;
        for (int32_t kill = 0; kill < 2000; ++kill)
            bows += drops(true);
        // 500 expected, 19 to a standard deviation; the 8.5 % of Java gives 170
        require(bows > 380 && bows < 620, "a mob does not drop its weapon one time in four");
        for (int32_t kill = 0; kill < 100; ++kill)
            require(drops(false) == 0, "a mob no player killed dropped its weapon");
    }

    // who hit it last gets the rewards when fire or a fall ends it, and a pet's kills count
    void theLastHitClaimsTheRewards(const std::filesystem::path &directory) {
        Arena arena(directory);
        const NetworkIdentifier id("hunter", 9301);
        ServerPlayer &player = arena.mOwner.getPlayers().try_emplace(id, id, 9301).first->second;
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(*arena.mLevel);
        player.setPosition(Vector3f(12.5f, 100.0f, 12.5f));
        player.setLoginState(ServerPlayer::LoginState::Spawned);

        const auto finish = [&](MobActor &mob) {
            mob.hurt(arena.mOwner, 1000.0f, ActorDamageSource::environment("death.attack.inFire", "Zombie"));
            require(!mob.isAlive(), "the fire did not kill the mob");
        };
        const auto orbs = [&] {
            size_t count = 0;
            for (const auto &entry: arena.mOwner.getActors())
                count += dynamic_cast<const ExperienceOrbActor *>(entry.second.get()) != nullptr ? 1 : 0;
            return count;
        };
        const auto burn = [&](Actor *attacker, int64_t later) {
            MobActor &zombie = arena.spawn("minecraft:zombie", Vector3f(2.5f, 100.0f, 2.5f));
            zombie.startDefinition(arena.mOwner);
            const size_t before = orbs();
            if (attacker != nullptr)
                require(zombie.hurt(arena.mOwner, 1.0f, attacker), "the first hit missed");
            for (int64_t tick = 0; tick < later; ++tick)
                ServerTickProbe::advance(arena.mOwner);
            finish(zombie);
            return orbs() > before;
        };
        require(!burn(nullptr, 0), "a mob nobody hit gave experience");
        require(burn(&player, 399), "a mob hit by a player and finished by fire gave no experience");
        require(!burn(&player, 400), "a hit claimed a death twenty seconds later");

        MobActor &wolf = arena.spawn("minecraft:wolf", Vector3f(4.5f, 100.0f, 2.5f));
        require(!burn(&wolf, 0), "a wild wolf claimed experience");
        wolf.startDefinition(arena.mOwner);
        require(wolf.tameTo(arena.mOwner, player, "minecraft:tameable", false) && wolf.isTamed(),
                "the wolf was not tamed");
        require(burn(&wolf, 0), "the kill of a tamed wolf gave no experience");

        // the weapon goes only to who strikes the last blow
        const auto weapons = [&](Actor *first, Actor *last) {
            const auto swords = [&] {
                return std::count_if(arena.mOwner.getItemEntities().begin(), arena.mOwner.getItemEntities().end(),
                                     [](const auto &item) {
                                         return !item->getItem().isAir()
                                                && item->getItem().mDefinition->getIdentifier() == "minecraft:iron_sword";
                                     });
            };
            const auto before = swords();
            for (int32_t kill = 0; kill < 60; ++kill) {
                MobActor &zombie = arena.spawn("minecraft:zombie", Vector3f(2.5f, 100.0f, 2.5f));
                zombie.startDefinition(arena.mOwner);
                for (int slot = 0; slot < MobEquipment::SLOT_COUNT; ++slot)
                    zombie.getEquipment().setSlot(slot, ItemStack::air());
                zombie.getEquipment().setSlot(MobEquipment::MAINHAND,
                                               arena.mOwner.createItemStack("minecraft:iron_sword", 1));
                if (first != nullptr)
                    zombie.hurt(arena.mOwner, 1.0f, first);
                if (last == nullptr)
                    finish(zombie);
                else
                    zombie.hurt(arena.mOwner, 1000.0f, last);
            }
            return swords() - before;
        };
        require(weapons(&player, nullptr) == 0, "a mob finished by fire dropped its weapon for an earlier hit");
        require(weapons(&wolf, nullptr) == 0, "a mob finished by fire dropped its weapon for the hit of a pet");
        require(weapons(nullptr, &player) > 0, "no mob killed by a player dropped its weapon");
        require(weapons(nullptr, &wolf) > 0, "no mob killed by a pet dropped its weapon");

        for (int32_t kill = 0; kill < 60; ++kill) {
            MobActor &blaze = arena.spawn("minecraft:blaze", Vector3f(2.5f, 100.0f, 2.5f));
            blaze.startDefinition(arena.mOwner);
            blaze.hurt(arena.mOwner, 1000.0f, &wolf);
        }
        bool rod = false;
        for (const auto &item: arena.mOwner.getItemEntities())
            rod = rod || (!item->getItem().isAir()
                          && item->getItem().mDefinition->getIdentifier() == "minecraft:blaze_rod");
        require(rod, "sixty blazes killed by a tamed wolf left no rod");
    }

    void pandaSitsAndEatsItsSnack(const std::filesystem::path &directory) {
        Arena arena(directory);
        MobActor &panda = arena.spawn("minecraft:panda", Vector3f(2.5f, 100.0f, 2.5f));
        panda.setOnGround(true);
        auto foods = json::parse(R"([{"name":"minecraft:bamboo"},{"name":"minecraft:cake"}])");
        SnackGoal snack(BehaviorItems(foods.get()), 1.0f, 10, 10, 1.0f);
        ItemActor *bamboo = arena.mOwner.dropItem(*arena.mLevel, panda.getPosition(),
                                                 arena.mOwner.createItemStack("minecraft:bamboo", 4), {}, 0);
        require(bamboo != nullptr && snack.canUse(arena.mOwner, panda), "the panda ignored nearby bamboo");
        snack.start(arena.mOwner, panda);
        snack.tick(arena.mOwner, panda);
        require(panda.getFlags().get(ActorFlag::Sitting) && panda.getFlags().get(ActorFlag::Eating)
                        && bamboo->getItem().mCount == 3 && !bamboo->isRemoved(),
                "the panda did not take one item from the pile and begin eating");
        for (int tick = 2; tick <= 100; ++tick)
            snack.tick(arena.mOwner, panda);
        require(snack.canContinueToUse(arena.mOwner, panda), "the panda swallowed before the animation delay");
        snack.tick(arena.mOwner, panda);
        require(panda.getEquipment().getSlot(MobEquipment::MAINHAND).isAir()
                        && !snack.canContinueToUse(arena.mOwner, panda),
                "the panda did not finish its snack");
        snack.stop(arena.mOwner, panda);
        require(!panda.getFlags().get(ActorFlag::Eating) && !panda.getFlags().get(ActorFlag::Sitting)
                        && !snack.canUse(arena.mOwner, panda),
                "the panda retained an eating flag or skipped the snack cooldown");
    }

    // walks to a block the test picks, searches nothing
    class FixedTargetGoal final : public BaseMoveToBlockGoal {
    public:
        FixedTargetGoal(Settings settings, const Vector3i &target) : BaseMoveToBlockGoal(settings) {
            setTarget(target);
        }

    protected:
        bool isValidTarget(ServerNetworkHandler &owner, MobActor &mob, const Vector3i &position) override {
            (void) owner;
            (void) mob;
            return position == getTarget();
        }
    };

    void moveToBlockRepathsEveryHundredTicks(const std::filesystem::path &directory) {
        Arena arena(directory);
        for (int32_t x = 0; x <= 10; ++x) {
            for (int32_t z = 0; z <= 2; ++z)
                arena.mLevel->setBlockState(x, 99, z, BlockState("minecraft:stone"));
        }
        MobActor &cow = arena.spawn("minecraft:cow", Vector3f(0.5f, 100.0f, 1.5f));
        cow.setOnGround(true);
        cow.getNavigation().setOptions(PathOptions());
        BaseMoveToBlockGoal::Settings move;
        move.mSpeed = 1.0f;
        move.mGoalRadius = 0.5f;
        FixedTargetGoal goal(move, Vector3i(8, 99, 1));
        goal.start(arena.mOwner, cow);
        PathFinder::tryReserveSearch(-1);
        cow.getNavigation().tick(arena.mOwner, cow);
        require(cow.getNavigation().getPath() != nullptr, "the walk found no path to its block");

        // the cow stands still and its path never runs out: only the goal's own repath replaces it
        for (int32_t tick = 1; tick < 100; ++tick)
            goal.tick(arena.mOwner, cow);
        require(cow.getNavigation().getPath() != nullptr, "the walk repathed before its 100th travel tick");
        goal.tick(arena.mOwner, cow);
        require(cow.getNavigation().getPath() == nullptr, "the walk did not repath on its 100th travel tick");
    }

    // a path made by hand, followed for one tick
    struct HandmadePath {
        Path mPath;
        PathOptions mOptions;
        std::optional<Vector3i> mDestination;

        size_t follow(Arena &arena, MobActor &mob) {
            const PathFollower &follower = PathFollower::of(mob);
            PathFollower::Step step{arena.mOwner, *arena.mLevel, mob, mOptions, mPath, mDestination, std::nullopt};
            follower.update(step, follower.position(step));
            return mPath.getIndex();
        }

        std::optional<Vector3f> aim(Arena &arena, MobActor &mob) {
            PathFollower::Step step{arena.mOwner, *arena.mLevel, mob, mOptions, mPath, mDestination, std::nullopt};
            return PathFollower::of(mob).aim(step);
        }
    };

    void walkersCutTheirCorners(const std::filesystem::path &directory) {
        Arena arena(directory);
        for (int32_t x = 0; x <= 4; ++x) {
            for (int32_t z = 0; z <= 4; ++z)
                arena.mLevel->setBlockState(x, 99, z, BlockState("minecraft:stone"));
        }
        HandmadePath corner;
        corner.mPath.add(Vector3f(0.5f, 100.0f, 1.5f));
        corner.mPath.add(Vector3f(1.5f, 100.0f, 1.5f));
        corner.mPath.add(Vector3f(1.5f, 100.0f, 2.5f));

        // open ground all the way: a walker still goes from point to point
        MobActor &cow = arena.spawn("minecraft:cow", Vector3f(0.5f, 100.0f, 1.5f));
        require(corner.follow(arena, cow) == 1, "a cow skipped a point of its path it only saw");

        // half a block from the corner, under the 0.6 a narrow mob accepts a point from
        cow.setPosition(Vector3f(1.0f, 100.0f, 1.5f));
        require(corner.follow(arena, cow) == 2, "a cow half a block from the corner still walked to its middle");
        const std::optional<Vector3f> aim = corner.aim(arena, cow);
        require(aim.has_value() && *aim == Vector3f(1.5f, 100.0f, 2.5f), "a cow past the corner aimed off its path");
    }

    void wideMobsAcceptPointsFromFarther(const std::filesystem::path &directory) {
        Arena arena(directory);
        const Vector3f spot(2.65f, 100.0f, 2.0f);
        HandmadePath narrow;
        narrow.mPath.add(Vector3f(2.0f, 100.0f, 2.0f));
        narrow.mPath.add(Vector3f(4.0f, 100.0f, 2.0f));
        HandmadePath wide = narrow;

        // 0.65 from the point: over the 0.6 of a cow, under the half width of a golem 1.4 wide
        require(narrow.follow(arena, arena.spawn("minecraft:cow", spot)) == 0, "a cow accepted a point past 0.6 blocks");
        require(wide.follow(arena, arena.spawn("minecraft:iron_golem", spot)) == 1,
                "an iron golem did not accept a point within half its width");
    }

    void swimmersCutStraightThroughWater(const std::filesystem::path &directory) {
        Arena arena(directory);
        for (int32_t x = 0; x <= 7; ++x) {
            for (int32_t z = 0; z <= 2; ++z) {
                for (int32_t y = 100; y <= 102; ++y)
                    arena.mLevel->setBlockState(x, y, z, BlockState("minecraft:water"));
            }
        }
        MobActor &dolphin = arena.spawn("minecraft:dolphin", Vector3f(1.5f, 101.0f, 1.5f));
        dolphin.startDefinition(arena.mOwner);
        HandmadePath open;
        open.mOptions = PathOptions::read(dolphin);
        for (int32_t x = 1; x <= 5; ++x)
            open.mPath.add(Vector3f((float) x + 0.5f, 101.0f, 1.5f), PathNodeType::Water);
        HandmadePath blocked = open;
        require(open.follow(arena, dolphin) == 4, "a dolphin did not swim straight to the last point in open water");

        arena.mLevel->setBlockState(4, 101, 1, BlockState("minecraft:stone"));
        require(blocked.follow(arena, dolphin) == 2, "a dolphin did not stop its cut at the last point before a stone");
    }

    void stuckWalksEnd(const std::filesystem::path &directory) {
        Arena arena(directory);
        for (int32_t x = 0; x <= 10; ++x) {
            for (int32_t z = 0; z <= 2; ++z)
                arena.mLevel->setBlockState(x, 99, z, BlockState("minecraft:stone"));
        }
        MobActor &cow = arena.spawn("minecraft:cow", Vector3f(0.5f, 100.0f, 1.5f));
        cow.setOnGround(true);
        PathNavigation &navigation = cow.getNavigation();
        navigation.setOptions(PathOptions());
        navigation.moveTo(Vector3f(8.5f, 100.0f, 1.5f), 1.0f);
        PathFinder::tryReserveSearch(-1);
        navigation.tick(arena.mOwner, cow);
        require(navigation.getPath() != nullptr, "the walk found no path");

        // the cow never moves: the navigation looks at it once more than 100 ticks went by
        for (int32_t tick = 1; tick <= 100; ++tick)
            navigation.tick(arena.mOwner, cow);
        require(!navigation.isDone(), "a stuck walk ended before its check");
        navigation.tick(arena.mOwner, cow);
        require(navigation.isDone() && !cow.getMoveControl().hasWanted(), "a stuck walk went on past its check");
    }

    // every cow asks again each tick, as a mob with no way to its target does
    void crowdsShareThePathSearches(const std::filesystem::path &directory) {
        Arena arena(directory);
        for (int32_t x = 0; x < 28; ++x) {
            for (int32_t z = 0; z < 16; ++z)
                arena.mLevel->setBlockState(x, 99, z, BlockState("minecraft:stone"));
        }

        const int32_t turns = 3;
        const int32_t row = 12;
        std::vector<MobActor *> cows;
        for (int32_t index = 0; index < turns * PathFinder::MAX_SEARCHES_PER_TICK; ++index) {
            const Vector3f position(2.5f + 2.0f * (float) (index % row), 100.0f, 2.5f + 2.0f * (float) (index / row));
            MobActor &cow = arena.spawn("minecraft:cow", position);
            cow.removeBehaviors(arena.mOwner);
            cows.push_back(&cow);
        }
        for (int32_t tick = 0; tick < 5; ++tick) {
            ServerTickProbe::advance(arena.mOwner);
            arena.mOwner.tickActors();
        }
        for (const MobActor *cow: cows)
            require(cow->isOnGround(), "a cow of the crowd does not stand on the floor");

        PathFinder::tryReserveSearch(-1);
        for (int32_t turn = 0; turn < turns; ++turn) {
            for (MobActor *cow: cows) {
                const Vector3f position = cow->getPosition();
                cow->getNavigation().moveTo(Vector3f(position.x, position.y, position.z + 4.0f), 1.0f);
            }
            ServerTickProbe::advance(arena.mOwner);
            arena.mOwner.tickActors();
        }
        for (const MobActor *cow: cows)
            require(!cow->getNavigation().getFollowedPath().isEmpty(), "a mob of a crowd never had its path searched");
    }

    void walkersTurnAndPickUpSpeed(const std::filesystem::path &directory) {
        Arena arena(directory);
        for (int32_t x = 0; x <= 10; ++x) {
            for (int32_t z = 0; z <= 2; ++z)
                arena.mLevel->setBlockState(x, 99, z, BlockState("minecraft:stone"));
        }
        MobActor &cow = arena.spawn("minecraft:cow", Vector3f(0.5f, 100.0f, 1.5f));
        cow.setOnGround(true);
        cow.setRotation(Vector3f());
        const Vector3f end(8.5f, 100.0f, 1.5f);
        cow.getNavigation().setOptions(PathOptions());
        cow.getNavigation().moveTo(end, 1.0f);
        PathFinder::tryReserveSearch(-1);
        cow.getNavigation().tick(arena.mOwner, cow);
        require(cow.getNavigation().getPath() != nullptr, "the walk found no path");

        MoveControl &control = cow.getMoveControl();
        JumpControl jump;
        control.setDefinition(EntityDefinitions::MovementControl());
        const auto walk = [&](const Vector3f &wanted) {
            control.setWantedPosition(wanted, 1.0f);
            control.tick(arena.mOwner, cow, jump);
        };
        const auto isNear = [](float value, float expected) { return std::fabs(value - expected) < 0.0001f; };

        // east is -90 degrees: 30 at most on the first tick; the speed starts at a tenth of the cow's 0.25
        walk(end);
        require(isNear(cow.getRotation().y, -30.0f), "a cow turned faster than its turn rate");
        require(isNear(cow.getTravelSpeed(), 0.025f) && isNear(cow.getLocalMoveVelocity().z, 0.025f),
                "a cow did not start at a tenth of its speed, forward");
        // ten times slower than asked, it turns twice as fast
        walk(end);
        require(isNear(cow.getRotation().y, -90.0f), "a cow did not turn faster while it sped up");
        require(isNear(cow.getTravelSpeed(), 0.05f), "a cow did not gain a tenth of its speed");

        // half a block from the end: half the speed
        cow.setPosition(Vector3f(8.0f, 100.0f, 1.5f));
        walk(end);
        require(isNear(cow.getTravelSpeed(), 0.125f), "a cow did not slow down at the end of its path");

        // 0.2 blocks away, under the root of 0.1: arrived
        cow.setPosition(Vector3f(8.3f, 100.0f, 1.5f));
        walk(end);
        require(!control.hasWanted() && cow.getLocalMoveVelocity().z == 0.0f, "a cow went on past its destination");
    }

    void breedingMobsCanReachEggSitesFromUnderwater(const std::filesystem::path &directory) {
        Arena arena(directory);
        for (int32_t x = 0; x < 8; ++x) {
            for (int32_t z = 0; z < 5; ++z) {
                arena.mLevel->setBlockState(x, 96, z, BlockState("minecraft:stone"));
                for (int32_t y = 97; y < 100; ++y) {
                    const char *block = x < 4 ? "minecraft:water" : y == 99 ? "minecraft:sand" : "minecraft:stone";
                    arena.mLevel->setBlockState(x, y, z, BlockState(block));
                }
            }
        }

        BaseMoveToBlockGoal::Settings move;
        move.mSearchRange = 10;
        move.mSearchHeight = 4;
        move.mGoalRadius = 1.5f;
        MobActor &turtle = arena.spawn("minecraft:turtle", Vector3f(1.5f, 97.0f, 2.5f));
        turtle.startDefinition(arena.mOwner);
        turtle.getNavigation().setOptions(PathOptions::read(turtle));
        LayEggGoal turtleEggs(move, "minecraft:turtle_egg", {"minecraft:sand"}, 2, {}, {});
        require(turtleEggs.canUse(arena.mOwner, turtle), "the underwater turtle did not find the sandy bank");
        turtleEggs.start(arena.mOwner, turtle);
        PathFinder::tryReserveSearch(-1);
        turtle.getNavigation().tick(arena.mOwner, turtle);
        const Path *shorePath = turtle.getNavigation().getPath();
        require(shorePath != nullptr && !shorePath->isEmpty() && shorePath->reachesTarget() && shorePath->last().y >= 100.0f,
                "the turtle did not navigate toward the shore above the waterline");

        MobActor &frog = arena.spawn("minecraft:frog", Vector3f(1.5f, 97.0f, 2.5f));
        frog.startDefinition(arena.mOwner);
        frog.getNavigation().setOptions(PathOptions::read(frog));
        move.mSearchHeight = 3;
        move.mGoalRadius = 1.7f;
        LayEggGoal frogspawn(move, "minecraft:frog_spawn", {"minecraft:water"}, 2, {}, {}, true, true);
        require(frogspawn.canUse(arena.mOwner, frog), "the underwater frog did not find the water surface");
        frogspawn.start(arena.mOwner, frog);
        frog.getNavigation().tick(arena.mOwner, frog);
        const Path *surfacePath = frog.getNavigation().getPath();
        require(surfacePath != nullptr && !surfacePath->isEmpty() && surfacePath->last().y >= 99.0f,
                "the frog did not navigate toward the surface");
    }

    // every sampled block the search tests, none a target
    class SampleCountingGoal final : public BaseMoveToBlockGoal {
    public:
        explicit SampleCountingGoal(Settings settings) : BaseMoveToBlockGoal(settings) {}

        int32_t mSamples = 0;

    protected:
        bool isValidTarget(ServerNetworkHandler &owner, MobActor &mob, const Vector3i &position) override {
            (void) owner;
            (void) mob;
            (void) position;
            ++mSamples;
            return false;
        }
    };

    void moveToBlockRollsEachSampleOnce(const std::filesystem::path &directory) {
        Arena arena(directory);
        // ground in five of the nine columns across the range: a roll over the other four finds none
        for (int32_t x = 0; x <= 4; ++x) {
            for (int32_t z = -4; z <= 4; ++z)
                arena.mLevel->setBlockState(x, 99, z, BlockState("minecraft:stone"));
        }
        MobActor &cow = arena.spawn("minecraft:cow", Vector3f(0.5f, 100.0f, 0.5f));
        BaseMoveToBlockGoal::Settings move;
        move.mSearchRange = 4;
        move.mSearchHeight = 2;
        move.mSearchCount = 200;
        SampleCountingGoal goal(move);
        require(!goal.canUse(arena.mOwner, cow), "the counting goal found a target");
        // one roll each: about 111 samples land on ground; ten rolls each would land nearly all 200
        require(goal.mSamples > 60 && goal.mSamples < 160,
                ("a sample rolled more than once, " + std::to_string(goal.mSamples) + " of 200 found ground").c_str());
    }

    void frogMovesOnlyToLandItCanReach(const std::filesystem::path &directory) {
        Arena arena(directory);
        // a pond walled up to y 103, dry stone past its east wall
        for (int32_t x = -1; x <= 7; ++x) {
            for (int32_t z = -1; z <= 5; ++z) {
                arena.mLevel->setBlockState(x, 96, z, BlockState("minecraft:stone"));
                const bool wall = x == -1 || x == 4 || z == -1 || z == 5;
                for (int32_t y = 97; y <= 103; ++y) {
                    if (x > 4 ? y <= 99 : wall)
                        arena.mLevel->setBlockState(x, y, z, BlockState("minecraft:stone"));
                    else if (y <= 99)
                        arena.mLevel->setBlockState(x, y, z, BlockState("minecraft:water"));
                }
            }
        }

        MobActor &frog = arena.spawn("minecraft:frog", Vector3f(1.5f, 98.0f, 2.5f));
        frog.startDefinition(arena.mOwner);
        frog.getNavigation().setOptions(PathOptions::read(frog));
        BaseMoveToBlockGoal::Settings move;
        move.mSpeed = 1.0f;
        move.mSearchRange = 6;
        move.mSearchHeight = 2;
        move.mGoalRadius = 0.5f;
        MoveToLandGoal walled(move);
        require(!walled.canUse(arena.mOwner, frog), "the frog picked land behind a wall it cannot cross");

        for (int32_t z = 0; z <= 4; ++z) {
            for (int32_t y = 100; y <= 103; ++y)
                arena.mLevel->setBlockState(4, y, z, BlockState("minecraft:air"));
        }
        MoveToLandGoal open(move);
        require(open.canUse(arena.mOwner, frog), "the frog did not pick the shore it can climb onto");
        open.start(arena.mOwner, frog);
        PathFinder::tryReserveSearch(-1);
        frog.getNavigation().tick(arena.mOwner, frog);
        const Path *path = frog.getNavigation().getPath();
        require(path != nullptr && !path->isEmpty() && path->last().x > 5.0f,
                "the frog did not aim past the edge of the land");
        require(open.canContinueToUse(arena.mOwner, frog),
                "the frog dropped the walk at once with a goal radius under the two blocks it aims past the land");

        // random samples over 17 layers: unsnapped, one in 17 would land on the shore's height
        move.mSearchCount = 80;
        move.mSearchHeight = 8;
        MoveToLandGoal sampled(move);
        require(sampled.canUse(arena.mOwner, frog), "the frog's sampled positions missed the shore");
    }

    void pathSearchKeepsItsLimits(const std::filesystem::path &directory) {
        Arena arena(directory);
        for (int32_t x = 0; x <= 24; ++x) {
            for (int32_t z = 1; z <= 3; ++z)
                arena.mLevel->setBlockState(x, 99, z, BlockState("minecraft:stone"));
        }
        MobActor &cow = arena.spawn("minecraft:cow", Vector3f(1.5f, 100.0f, 2.5f));
        const Vector3f target(21.5f, 100.0f, 2.5f);
        PathFinder &finder = PathFinder::get();
        Path path;
        PathFinder::Limits limits;
        require(finder.findPath(*arena.mLevel, cow, cow.getSize(), target, PathOptions(), limits, path)
                        && path.reachesTarget(),
                "a search with the default limits did not cross 20 blocks of open ground");

        // the start is 20 blocks off: its nearest neighbours 19
        limits.mMaxDistance = 19.0f;
        require(!finder.findPath(*arena.mLevel, cow, cow.getSize(), target, PathOptions(), limits, path),
                "a search kept nodes at its distance bound from the target");
        limits.mMaxDistance = 19.5f;
        require(finder.findPath(*arena.mLevel, cow, cow.getSize(), target, PathOptions(), limits, path)
                        && path.reachesTarget(),
                "a search dropped nodes inside its distance bound");

        limits.mMaxDistance = -1.0f;
        limits.mMaxExpansions = 5;
        require(finder.findPath(*arena.mLevel, cow, cow.getSize(), target, PathOptions(), limits, path)
                        && !path.reachesTarget(),
                "a search ran past its node budget");
    }

    void mobPathsStopAtTheFollowRange(const std::filesystem::path &directory) {
        Arena arena(directory);
        for (int32_t x = 0; x <= 24; ++x) {
            for (int32_t z = 1; z <= 3; ++z)
                arena.mLevel->setBlockState(x, 99, z, BlockState("minecraft:stone"));
        }
        MobActor &cow = arena.spawn("minecraft:cow", Vector3f(1.5f, 100.0f, 2.5f));
        const float range = cow.getFollowRange();
        require(range >= 2.0f && range <= 22.0f && closeTo(range, std::floor(range)),
                "the cow's follow range does not fit the test floor");

        // the start's nearest neighbour is a block closer than the target: at the follow range it is dropped
        const Vector3f inside(2.5f + range - 1.0f, 100.0f, 2.5f);
        const Vector3f outside(2.5f + range, 100.0f, 2.5f);
        PathFinder &finder = PathFinder::get();
        Path path;
        require(finder.findPath(*arena.mLevel, cow, inside, PathOptions(), path) && path.reachesTarget(),
                "a mob's path did not reach a target inside its follow range");
        require(!finder.findPath(*arena.mLevel, cow, outside, PathOptions(), path),
                "a mob's path kept nodes at its follow range from the target");

        cow.setOnGround(true);
        cow.getNavigation().setOptions(PathOptions());
        cow.getNavigation().moveTo(outside, 1.0f);
        PathFinder::tryReserveSearch(-1);
        cow.getNavigation().tick(arena.mOwner, cow);
        require(cow.getNavigation().isDone(), "the navigation walked towards a target past the follow range");
    }

    void pathSearchStopsAfterTheGamesNodeBudget(const std::filesystem::path &directory) {
        Arena arena(directory);
        for (int32_t chunkX = 2; chunkX <= 9; ++chunkX) {
            arena.mLevel->dropChunk(chunkX, 0);
            arena.mLevel->insertChunk(LevelChunk(chunkX, 0)).setPopulated(true);
        }
        // a strip one block wide over the void: each node pops the next one along, the start first
        for (int32_t x = 0; x <= 145; ++x)
            arena.mLevel->setBlockState(x, 99, 2, BlockState("minecraft:stone"));

        MobActor &cow = arena.spawn("minecraft:cow", Vector3f(0.5f, 100.0f, 2.5f));
        PathFinder &finder = PathFinder::get();
        Path path;
        const PathFinder::Limits limits;
        require(finder.findPath(*arena.mLevel, cow, cow.getSize(), Vector3f(139.5f, 100.0f, 2.5f), PathOptions(),
                                limits, path)
                        && path.reachesTarget(),
                "a search did not reach the 140th node it pops");
        require(finder.findPath(*arena.mLevel, cow, cow.getSize(), Vector3f(140.5f, 100.0f, 2.5f), PathOptions(),
                                limits, path)
                        && !path.reachesTarget(),
                "a search popped more than the game's 140 nodes");
    }

    void pathSearchKeepsEveryNodeItReaches(const std::filesystem::path &directory) {
        Arena arena(directory);
        for (int32_t chunkX = 2; chunkX <= 8; ++chunkX) {
            arena.mLevel->dropChunk(chunkX, 0);
            arena.mLevel->insertChunk(LevelChunk(chunkX, 0)).setPopulated(true);
        }
        // a water tube three blocks across: each step down its middle opens seven new nodes, 130 steps over nine
        // hundred
        for (int32_t x = -1; x <= 135; ++x) {
            for (int32_t y = 99; y <= 101; ++y) {
                for (int32_t z = 1; z <= 3; ++z)
                    arena.mLevel->setBlockState(x, y, z, BlockState("minecraft:water"));
            }
        }

        MobActor &cow = arena.spawn("minecraft:cow", Vector3f(0.5f, 100.0f, 2.5f));
        PathOptions swim;
        swim.mCanWalk = false;
        swim.mCanSwim = true;
        Path path;
        require(PathFinder::get().findPath(*arena.mLevel, cow, ActorSize{0.5f, 0.5f}, Vector3f(130.5f, 100.0f, 2.5f),
                                           swim, PathFinder::Limits(), path)
                        && path.reachesTarget(),
                "a search dropped the nodes it reached past nine hundred");
    }

    void pathSearchHeadsForTheTarget(const std::filesystem::path &directory) {
        Arena arena(directory);
        for (int32_t chunkX = 2; chunkX <= 6; ++chunkX) {
            arena.mLevel->dropChunk(chunkX, 0);
            arena.mLevel->insertChunk(LevelChunk(chunkX, 0)).setPopulated(true);
        }
        // a corridor two blocks wide ends two blocks short of the target, a lane round its end leads on
        for (int32_t x = 0; x <= 98; ++x) {
            arena.mLevel->setBlockState(x, 99, 1, BlockState("minecraft:stone"));
            arena.mLevel->setBlockState(x, 99, 2, BlockState("minecraft:stone"));
        }
        for (int32_t x = 98; x <= 100; ++x)
            arena.mLevel->setBlockState(x, 99, 0, BlockState("minecraft:stone"));
        arena.mLevel->setBlockState(100, 99, 1, BlockState("minecraft:stone"));

        // the game's weighted estimate pops 101 nodes, the near side of the corridor then the lane; an exact
        // estimate pops the whole far side of the corridor first and runs out of nodes
        MobActor &cow = arena.spawn("minecraft:cow", Vector3f(0.5f, 100.0f, 1.5f));
        Path path;
        require(PathFinder::get().findPath(*arena.mLevel, cow, cow.getSize(), Vector3f(100.5f, 100.0f, 1.5f),
                                           PathOptions(), PathFinder::Limits(), path)
                        && path.reachesTarget(),
                "a search widened around a dead end instead of heading for the target");
    }

    // a lane of stone one block wide along z 1, its surface at y 100
    void layLane(Arena &arena, int32_t length) {
        for (int32_t x = 0; x < length; ++x)
            arena.mLevel->setBlockState(x, 99, 1, BlockState("minecraft:stone"));
    }

    bool reaches(Arena &arena, const MobActor &mob, const Vector3f &target, const PathOptions &options, Path &path) {
        return PathFinder::get().findPath(*arena.mLevel, mob, mob.getSize(), target, options, PathFinder::Limits(), path)
               && path.reachesTarget();
    }

    void pathsHoldEveryNode(const std::filesystem::path &directory) {
        Arena arena(directory);
        layLane(arena, 7);
        arena.mLevel->setBlockState(3, 100, 1, BlockState("minecraft:smooth_stone_slab"));
        MobActor &cow = arena.spawn("minecraft:cow", Vector3f(1.5f, 100.0f, 1.5f));
        Path path;
        require(reaches(arena, cow, Vector3f(5.5f, 100.0f, 1.5f), PathOptions(), path), "a slab stopped a cow");
        // the start and the slab's own block among them, in no straight line cut short
        require(path.size() == 5, "a path does not hold each of its five nodes");
        for (size_t index = 0; index < path.size(); ++index)
            require(path.at(index) == Vector3f(1.5f + (float) index, 100.0f, 1.5f)
                            && (index == 0 || path.getType(index) == PathNodeType::Ground),
                    "a node is not the block the mob stands in");
    }

    void wideMobsWalkBetweenTheirBlocks(const std::filesystem::path &directory) {
        Arena arena(directory);
        for (int32_t x = 0; x <= 8; ++x) {
            for (int32_t z = 0; z <= 4; ++z)
                arena.mLevel->setBlockState(x, 99, z, BlockState("minecraft:stone"));
        }
        // 1.4 wide: two blocks across, a node is the low corner of them
        MobActor &golem = arena.spawn("minecraft:iron_golem", Vector3f(2.0f, 100.0f, 2.0f));
        Path path;
        require(reaches(arena, golem, Vector3f(6.5f, 100.0f, 2.5f), PathOptions(), path), "a golem found no way");
        require(path.at(0) == Vector3f(2.0f, 100.0f, 2.0f) && path.last() == Vector3f(7.0f, 100.0f, 3.0f),
                "a wide mob's nodes are not the middle of the four blocks it fills");
    }

    void pathsDropThreeBlocks(const std::filesystem::path &directory) {
        Arena arena(directory);
        layLane(arena, 3);
        for (int32_t x = 3; x <= 6; ++x)
            arena.mLevel->setBlockState(x, 96, 1, BlockState("minecraft:stone"));
        MobActor &cow = arena.spawn("minecraft:cow", Vector3f(1.5f, 100.0f, 1.5f));
        Path path;
        require(reaches(arena, cow, Vector3f(5.5f, 97.0f, 1.5f), PathOptions(), path), "a path refused a drop of 3");

        for (int32_t x = 3; x <= 6; ++x) {
            arena.mLevel->setBlockState(x, 96, 1, BlockState("minecraft:air"));
            arena.mLevel->setBlockState(x, 95, 1, BlockState("minecraft:stone"));
        }
        require(!reaches(arena, cow, Vector3f(5.5f, 96.0f, 1.5f), PathOptions(), path), "a path took a drop of 4");
    }

    void pathsKeepOffWhatHurts(const std::filesystem::path &directory) {
        Arena arena(directory);
        layLane(arena, 7);
        MobActor &cow = arena.spawn("minecraft:cow", Vector3f(1.5f, 100.0f, 1.5f));
        MobActor &blaze = arena.spawn("minecraft:blaze", Vector3f(1.5f, 100.0f, 1.5f));
        const Vector3f target(5.5f, 100.0f, 1.5f);
        PathOptions careful;
        careful.mAvoidDamageBlocks = true;
        Path path;

        // avoid_damage_blocks knows fires, not berry bushes
        arena.mLevel->setBlockState(3, 100, 1, BlockState("minecraft:sweet_berry_bush"));
        require(reaches(arena, cow, target, careful, path), "a berry bush stopped a careful cow");
        arena.mLevel->setBlockState(3, 100, 1, BlockState("minecraft:fire"));
        require(!reaches(arena, cow, target, careful, path), "a careful cow walked through fire");
        arena.mLevel->setBlockState(3, 100, 1, BlockState("minecraft:air"));

        // no mob needs the option to keep off magma, but one that does not burn walks on it
        arena.mLevel->setBlockState(3, 99, 1, BlockState("minecraft:magma"));
        require(!reaches(arena, cow, target, PathOptions(), path), "a cow walked over magma");
        require(reaches(arena, blaze, target, PathOptions(), path), "magma stopped a blaze");
    }

    void pathsStopAtFences(const std::filesystem::path &directory) {
        Arena arena(directory);
        layLane(arena, 7);
        MobActor &cow = arena.spawn("minecraft:cow", Vector3f(1.5f, 100.0f, 1.5f));
        const Vector3f target(5.5f, 100.0f, 1.5f);
        Path path;
        arena.mLevel->setBlockState(3, 100, 1, BlockState("minecraft:stone"));
        require(reaches(arena, cow, target, PathOptions(), path) && path.at(2) == Vector3f(3.5f, 101.0f, 1.5f),
                "a cow did not climb over a block");
        arena.mLevel->setBlockState(3, 100, 1, BlockState("minecraft:oak_fence"));
        require(!reaches(arena, cow, target, PathOptions(), path) && !path.isEmpty(),
                "a path went over a fence, or none led up to it");
    }

    void closedDoorsStopWhoCannotOpenThem(const std::filesystem::path &directory) {
        Arena arena(directory);
        layLane(arena, 7);
        // a half door alone stands closed across the lane, under a ceiling that keeps the cow from climbing over it
        arena.mLevel->setBlockState(3, 100, 1, BlockState("minecraft:wooden_door"));
        arena.mLevel->setBlockState(3, 102, 1, BlockState("minecraft:stone"));
        MobActor &cow = arena.spawn("minecraft:cow", Vector3f(1.5f, 100.0f, 1.5f));
        const Vector3f target(5.5f, 100.0f, 1.5f);
        PathOptions options;
        Path path;
        require(!reaches(arena, cow, target, options, path), "a cow went through a closed door");
        options.mCanOpenDoors = true;
        require(reaches(arena, cow, target, options, path), "a door stopped a mob whose paths go through them");
    }

    void frogSwallowsPrey(const std::filesystem::path &directory) {
        Arena arena(directory);
        MobActor &frog = arena.spawn("minecraft:frog", Vector3f(2.5f, 100.0f, 2.5f));
        auto &cube = static_cast<AbstractSlimeActor &>(
                arena.spawn("minecraft:magma_cube", Vector3f(3.5f, 100.0f, 2.5f)));
        cube.setSizeVariant(AbstractSlimeActor::SMALL_SIZE);
        const int64_t prey = cube.getUniqueId();

        const auto smallPrey = json::parse(R"({"test":"is_variant","value":1})");
        require(EntityFilter::test(*smallPrey, arena.mOwner, cube),
                "the frog's prey filter did not see the magma cube's live size");

        const auto loot = frog.rollLoot(arena.mOwner, "loot_tables/entities/frog.json", &cube);
        const char *froglights[] = {"minecraft:ochre_froglight", "minecraft:verdant_froglight",
                                    "minecraft:pearlescent_froglight"};
        const int32_t variant = frog.getVariant();
        require(variant >= 0 && variant < 3 && loot.size() == 1
                        && loot.front().mDefinition->getIdentifier() == froglights[variant],
                "magma cube prey did not roll one frog-coloured froglight");

        require(frog.setTarget(arena.mOwner, cube.getRuntimeId()), "the frog did not take its target");
        EatMobGoal goal(0.3f, 16.0f, 1.75f, 0.75f, 2, "tongue", "loot_tables/entities/frog.json");
        require(goal.canUse(arena.mOwner, frog), "the frog did not start hunting");
        goal.start(arena.mOwner, frog);
        goal.tick(arena.mOwner, frog);
        require(frog.getFlags().get(ActorFlag::EatingMob) && cube.getMotion().x < 0.0f,
                "the frog did not pull prey into its tongue animation");
        goal.tick(arena.mOwner, frog);
        goal.tick(arena.mOwner, frog);
        require(arena.mOwner.getActors().contains(prey), "the frog swallowed before its animation finished");
        goal.tick(arena.mOwner, frog);
        require(!arena.mOwner.getActors().contains(prey) && !frog.getFlags().get(ActorFlag::EatingMob),
                "the frog did not finish swallowing the prey");
    }

    void aquaticGoalsRunThroughTheRegistry(const std::filesystem::path &directory) {
        const auto packRoot = directory / "managed-aquatic-goals";
        std::filesystem::create_directories(packRoot / "entities");
        std::ofstream(packRoot / "entities" / "frog.json") << R"({
            "minecraft:entity": {
                "description": {"identifier": "minecraft:frog"},
                "components": {
                    "minecraft:behavior.eat_mob": {
                        "priority": 0, "reach_mob_distance": 1.75, "eat_animation_time": 0.1, "pull_in_force": 0.75
                    }
                }
            }
        })";
        std::ofstream(packRoot / "entities" / "dolphin.json") << R"({
            "minecraft:entity": {
                "description": {"identifier": "minecraft:dolphin"},
                "components": {
                    "minecraft:navigation.swim": {"can_swim": true, "can_walk": false},
                    "minecraft:behavior.swim_with_entity": {
                        "priority": 0, "success_rate": 1.0, "search_range": 6.0, "stop_distance": 1.0,
                        "state_check_interval": 0.05, "chance_to_stop": 1.0
                    }
                }
            }
        })";
        BehaviorPack pack;
        pack.mPath = packRoot.string();
        {
            Arena arena(directory);
            EntityDefinitions::loadPacks({pack});
            for (int32_t x = 1; x <= 4; ++x)
                arena.mLevel->setBlockState(x, 99, 2, BlockState("minecraft:stone"));
            for (int32_t x = 9; x <= 15; ++x) {
                for (int32_t z = 1; z <= 3; ++z) {
                    for (int32_t y = 99; y <= 102; ++y)
                        arena.mLevel->setBlockState(x, y, z, BlockState("minecraft:water"));
                }
            }

            auto &frog = arena.spawn("minecraft:frog", Vector3f(2.5f, 100.0f, 2.5f));
            auto &cube = static_cast<AbstractSlimeActor &>(
                    arena.spawn("minecraft:magma_cube", Vector3f(3.5f, 100.0f, 2.5f)));
            cube.setSizeVariant(AbstractSlimeActor::SMALL_SIZE);
            cube.removeBehaviors(arena.mOwner);
            const int64_t prey = cube.getUniqueId();
            require(frog.setTarget(arena.mOwner, cube.getRuntimeId()), "the managed frog rejected its prey");

            auto &dolphin = arena.spawn("minecraft:dolphin", Vector3f(10.5f, 100.0f, 2.5f));
            auto &companion = arena.spawn("minecraft:cod", Vector3f(14.5f, 100.0f, 2.5f));
            companion.removeBehaviors(arena.mOwner);
            require(dolphin.getComponent("minecraft:navigation.swim") != nullptr,
                    "the managed dolphin did not load the test pack");
            arena.mOwner.tickActors();
            require(frog.getLevelEntity().all_of<GoalSelectorComponent>()
                            && frog.getFlags().get(ActorFlag::EatingMob) && cube.getMotion().x < 0.0f,
                    "the frog's registered goal did not start its tongue attack");
            require(dolphin.getLevelEntity().all_of<GoalSelectorComponent>() && !dolphin.getNavigation().isDone(),
                    "the dolphin's registered goal did not navigate toward its companion");

            for (int32_t tick = 0; tick < 4; ++tick) {
                ServerTickProbe::advance(arena.mOwner);
                arena.mOwner.tickActors();
            }
            require(arena.mOwner.getActor(prey) == nullptr && !frog.getFlags().get(ActorFlag::EatingMob),
                    "the registered frog goal did not finish and release its prey");
        }
        EntityDefinitions::loadPacks({});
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
        // a baby able to breed waits a whole cooldown once it is grown, 60 seconds by default
        Tag grown = reloaded.saveNbt();
        reloaded.onInteract(arena.mOwner, player);
        require(grown.getInt("BreedCooldown", 0) == 1200 && !reloaded.isInLove(),
                "a mob that just grew up did not wait before breeding");
        grown.putInt("BreedCooldown", 0);
        reloaded.loadNbt(grown);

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
        // a tame mob only breeds with another one
        Tag tamed = frog.saveNbt();
        tamed.putByte("IsTamed", 1);
        frog.loadNbt(tamed);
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

    void pandaRollsForwardInTimedBounces(const std::filesystem::path &directory) {
        Arena arena(directory);
        MobActor &panda = arena.spawn("minecraft:panda", Vector3f(2.5f, 100.0f, 2.5f));
        panda.getFlags().set(ActorFlag::Baby, false);
        panda.setOnGround(true);
        RollGoal roll(1.0f);
        require(roll.canUse(arena.mOwner, panda), "the panda could not roll on dry ground");
        roll.start(arena.mOwner, panda);
        roll.tick(arena.mOwner, panda);
        require(panda.getFlags().get(ActorFlag::Rolling) && closeTo(panda.getMotion().y, 0.27f)
                        && closeTo(panda.getMotion().z, 0.2f),
                "the panda did not start rolling in its facing direction");
        for (int32_t tick = 1; tick <= 7; ++tick)
            roll.tick(arena.mOwner, panda);
        require(closeTo(panda.getMotion().z, 0.0f), "the roll did not pause for its second bounce");
        for (int32_t tick = 8; tick <= 32; ++tick)
            roll.tick(arena.mOwner, panda);
        require(!roll.canContinueToUse(arena.mOwner, panda), "the panda rolled past the final tick");
        roll.stop(arena.mOwner, panda);
        require(!panda.getFlags().get(ActorFlag::Rolling), "the rolling flag remained set after the goal stopped");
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
        LayEggGoal goal(move, "minecraft:frog_spawn", {"minecraft:water"}, 1, {}, {}, true, true);
        require(goal.canUse(arena.mOwner, frog), "the frog did not find a source-water site");
        goal.start(arena.mOwner, frog);
        goal.tick(arena.mOwner, frog);
        // no path leads to the water it is in: the first block found next to it
        const Vector3i spawn(2, 100, 3);
        require(arena.mLevel->getBlockState(spawn.x, spawn.y, spawn.z).mName == "minecraft:frog_spawn"
                        && arena.mLevel->isUpdateScheduled(spawn),
                "the frog did not lay frogspawn and schedule its hatch");
    }

    void lazyPandaRestingPoses(const std::filesystem::path &directory) {
        Arena arena(directory);
        MobActor &panda = arena.spawn("minecraft:panda", Vector3f(2.5f, 100.0f, 2.5f));
        panda.setOnGround(true);
        RandomPoseGoal sitting(ActorFlag::Sitting, 1.0f, 1.0f, 20, 40);
        require(sitting.canUse(arena.mOwner, panda), "the panda did not sit while resting");
        sitting.start(arena.mOwner, panda);
        require(panda.getFlags().get(ActorFlag::Sitting) && sitting.canContinueToUse(arena.mOwner, panda),
                "the panda did not hold its sitting pose for the minimum duration");
        sitting.stop(arena.mOwner, panda);
        require(!panda.getFlags().get(ActorFlag::Sitting) && !sitting.canUse(arena.mOwner, panda),
                "the panda ignored the sitting cooldown");

        RandomPoseGoal lying(ActorFlag::LyingDown, 1.0f, 1.0f, 0, 0);
        require(lying.canUse(arena.mOwner, panda), "the panda did not lie down while resting");
        lying.start(arena.mOwner, panda);
        require(panda.getFlags().get(ActorFlag::LyingDown) && !lying.canContinueToUse(arena.mOwner, panda),
                "the panda did not enter the lying pose or follow its configured stop chance");
        lying.stop(arena.mOwner, panda);
        require(!panda.getFlags().get(ActorFlag::LyingDown), "the panda kept lying down after the goal stopped");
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

    void worriedPandaReactsToThunder(const std::filesystem::path &directory) {
        Arena arena(directory);
        MobActor &panda = arena.spawn("minecraft:panda", Vector3f(2.5f, 100.0f, 2.5f));
        ScaredGoal fear(0, 0);
        arena.mLevel->setRainingState(true);
        require(!fear.canUse(arena.mOwner, panda), "rain alone scared the panda");
        arena.mLevel->setThunderingState(true);
        require(fear.canUse(arena.mOwner, panda), "the panda ignored thunder");
        fear.start(arena.mOwner, panda);
        require(panda.getFlags().get(ActorFlag::Scared), "the panda did not show its fear pose");
        arena.mLevel->setBlockState(2, 100, 2, BlockState("minecraft:water"));
        require(!fear.canContinueToUse(arena.mOwner, panda), "the panda remained scared in water");
        fear.stop(arena.mOwner, panda);
        require(!panda.getFlags().get(ActorFlag::Scared), "the panda kept its fear pose after stopping");
    }

    void mobKnockbackLift(const std::filesystem::path &directory) {
        Arena arena(directory);
        MobActor &zombie = arena.spawn("minecraft:zombie", Vector3f(0.5f, 100.0f, 0.5f));
        zombie.setMotion(Vector3f(0.0f, 0.0f, 0.0f));
        zombie.knockBack(1.0f, 0.0f, 0.4f, 1.0f);
        require(closeTo(zombie.getMotion().y, 0.48f), "a mob was not lifted by 1.2 times the power");
        require(closeTo(zombie.getMotion().x, 0.4f), "the horizontal push changed");
    }

    void gravityFollowsTheDefinition(const std::filesystem::path &directory) {
        const auto packRoot = directory / "gravity-pack";
        std::filesystem::create_directories(packRoot / "entities");
        std::ofstream(packRoot / "entities" / "floating.json") << R"({
            "minecraft:entity": {
                "description": {"identifier": "test:floating"},
                "component_groups": {"heavy": {"minecraft:physics": {}}},
                "components": {"minecraft:physics": {"has_gravity": false}}
            }
        })";
        Arena arena(directory);
        BehaviorPack pack;
        pack.mPath = packRoot.string();
        EntityDefinitions::loadPacks({pack});
        require(EntityDefinitions::find("test:floating") != nullptr, "the gravity test pack did not load");

        CowActor cow(501, "test:floating");
        cow.getAttributes() = ActorAttributes::createActorDefaults();
        cow.setPosition(Vector3f(2.5f, 110.0f, 2.5f));
        cow.moveToLevel(*arena.mLevel);
        for (int tick = 0; tick < 20; ++tick)
            cow.tickMovement(arena.mOwner);
        require(closeTo(cow.getPosition().y, 110.0f), "an entity without gravity fell");
        cow.addComponentGroup("heavy");
        cow.tickMovement(arena.mOwner);
        cow.tickMovement(arena.mOwner);
        require(cow.getPosition().y < 110.0f, "a group giving gravity back did not make the entity fall");

        // a fish has no gravity: what pulls it down out of the water is in its tick, before its travel
        MobActor &cod = arena.spawn("minecraft:cod", Vector3f(0.5f, 110.0f, 0.5f));
        cod.removeBehaviors(arena.mOwner);
        cod.setMotion(Vector3f(0.0f, 0.0f, 0.0f));
        for (int tick = 0; tick < 5; ++tick)
            cod.tick(arena.mOwner);
        require(cod.getPosition().y < 110.0f, "a fish out of the water floats in the air");
        EntityDefinitions::loadPacks({});
    }

    void turningKeepsTheHead(const std::filesystem::path &directory) {
        Arena arena(directory);
        MobActor &cow = arena.spawn("minecraft:cow", Vector3f(0.5f, 100.0f, 0.5f));
        cow.setRotation(Vector3f(0.0f, 30.0f, 30.0f));
        ScriptActorActions::setRotation(arena.mOwner, cow, 0.0f, -90.0f);
        require(closeTo(cow.getRotation().y, -90.0f) && closeTo(cow.getRotation().z, 30.0f),
                "turning an entity moved its head");

        cow.getLookControl().clear();
        cow.getLookControl().tick(cow);
        require(closeTo(cow.getRotation().z, -15.0f), "the head stayed further than 75 degrees from the body");
        cow.getLookControl().tick(cow);
        require(closeTo(cow.getRotation().z, -25.0f), "the head did not turn back towards the body");
        for (int tick = 0; tick < 12; ++tick)
            cow.getLookControl().tick(cow);
        require(closeTo(cow.getRotation().z, -90.0f), "the head did not come back over the body");

        const Vector3f south(0.5f, 100.0f, 10.5f);
        cow.getLookControl().setLookAt(south);
        cow.getLookControl().tick(cow);
        require(closeTo(cow.getRotation().z, -80.0f) && closeTo(cow.getRotation().y, -90.0f),
                "a look without a rate did not turn the head alone, by 10 degrees");
        require(cow.getRotation().x > 0.0f, "the cow did not look down at a point below its head");
        cow.getLookControl().setLookAt(south, 30.0f);
        cow.getLookControl().tick(cow);
        require(closeTo(cow.getRotation().z, -50.0f), "the head did not turn at the rate asked");
        cow.getLookControl().tick(cow);
        require(closeTo(cow.getRotation().z, -60.0f) && closeTo(cow.getRotation().x, 0.0f),
                "a look was used for more than one tick");
        cow.getLookControl().setWantedRotation(-20.0f, -90.0f, 5.0f, 8.0f);
        cow.getLookControl().tick(cow);
        require(closeTo(cow.getRotation().z, -65.0f) && closeTo(cow.getRotation().x, -8.0f),
                "the head did not turn towards the angles asked");
    }

    void bodyFollowsTheHead(const std::filesystem::path &directory) {
        Arena arena(directory);
        MobActor &cow = arena.spawn("minecraft:cow", Vector3f(0.5f, 100.0f, 0.5f));
        cow.setRotation(Vector3f(0.0f, 0.0f, 60.0f));
        cow.setMotion(Vector3f());
        BodyControl body;
        body.tick(cow);
        for (int tick = 0; tick < 11; ++tick) {
            require(closeTo(cow.getBodyRotation(), 0.0f), "the body moved before its head was still for long");
            body.tick(cow);
        }
        // eleven still ticks bring it within 67.5 degrees, fifteen within 37.5, twenty all the way
        for (int tick = 11; tick < 15; ++tick)
            body.tick(cow);
        require(closeTo(cow.getBodyRotation(), 22.5f), "the body did not close in on a still head");
        for (int tick = 15; tick < 20; ++tick)
            body.tick(cow);
        require(closeTo(cow.getBodyRotation(), 60.0f) && closeTo(cow.getRotation().y, 0.0f),
                "the body did not reach its head, or took the yaw with it");

        cow.setMotion(Vector3f(0.1f, 0.0f, 0.0f));
        body.tick(cow);
        require(closeTo(cow.getBodyRotation(), 35.0f) && closeTo(cow.getRotation().z, 60.0f),
                "a moving mob's body did not turn to its yaw by 25 degrees");

        cow.getFlags().set(ActorFlag::BodyRotationBlocked, true);
        body.tick(cow);
        require(closeTo(cow.getBodyRotation(), 35.0f), "a blocked body turned");
        cow.getFlags().set(ActorFlag::BodyRotationBlocked, false);
        cow.getFlags().set(ActorFlag::BodyRotationAlwaysFollowsHead, true);
        cow.setMotion(Vector3f());
        body.tick(cow);
        require(closeTo(cow.getBodyRotation(), 60.0f), "a body that follows the head did not");
    }

    void headFollowsTheBox(const std::filesystem::path &directory) {
        Arena arena(directory);
        MobActor &cow = arena.spawn("minecraft:cow", Vector3f(0.5f, 100.0f, 0.5f));
        cow.setRotation(Vector3f(0.0f, 0.0f, 90.0f));
        const ActorSize size = cow.getSize();
        const Vector3f head = LookControl::headOf(cow);
        require(closeTo(head.x, 0.5f - 0.85f * size.mWidth) && closeTo(head.z, 0.5f)
                        && closeTo(head.y, 100.0f + 0.85f * size.mHeight),
                "the head of a cow is not ahead of it, where it looks");

        MobActor &zombie = arena.spawn("minecraft:zombie", Vector3f(4.5f, 100.0f, 0.5f));
        const Vector3f straight = LookControl::headOf(zombie);
        require(closeTo(straight.x, 4.5f) && closeTo(straight.z, 0.5f), "the head of a zombie is not above its feet");
    }

    void boxesFollowTheDefinition(const std::filesystem::path &directory) {
        Arena arena(directory);
        const auto measures = [](const MobActor &mob, float width, float height) {
            const ActorSize size = mob.getSize();
            return closeTo(size.mWidth, width) && closeTo(size.mHeight, height);
        };
        const MobActor &skeleton = arena.spawn("minecraft:wither_skeleton", Vector3f(4.5f, 100.0f, 0.5f));
        require(measures(skeleton, 0.864f, 2.412f), "the box of a wither skeleton left its scale out");

        MobActor &zombie = arena.spawn("minecraft:zombie", Vector3f(0.5f, 100.0f, 0.5f));
        require(measures(zombie, 0.6f, 1.9f), "a zombie did not get the box of its definition");
        EntityDataMap sent;
        zombie.takeChangedData(sent);
        sent.mEntries.clear();
        zombie.addComponentGroup("minecraft:zombie_baby");
        require(measures(zombie, 0.49f, 0.98f), "a baby zombie kept the box of an adult");

        zombie.takeChangedData(sent);
        float scale = 0.0f, width = 0.0f, height = 0.0f;
        for (const EntityDataEntry &entry: sent.mEntries) {
            if (entry.mId == ActorFlags::SCALE_DATA_ID)
                scale = entry.mFloatValue;
            else if (entry.mId == ActorFlags::WIDTH_DATA_ID)
                width = entry.mFloatValue;
            else if (entry.mId == ActorFlags::HEIGHT_DATA_ID)
                height = entry.mFloatValue;
        }
        require(closeTo(scale, 0.5f) && closeTo(width, 0.98f) && closeTo(height, 1.96f),
                "the viewers were not told the scale and the unscaled box of a baby");

        sent.mEntries.clear();
        zombie.takeChangedData(sent);
        require(sent.mEntries.empty(), "actor data that did not change was sent again");
        zombie.getFlags().set(ActorFlag::Angry, true);
        zombie.takeChangedData(sent);
        require(sent.mEntries.size() == 1 && sent.mEntries[0].mId == ActorFlags::FLAGS_DATA_ID
                        && sent.mEntries[0].mLongValue == zombie.getFlags().getLowBits(),
                "a changed flag did not reach the viewers");
    }

    void smallMovesWait(const std::filesystem::path &directory) {
        Arena arena(directory);
        MobActor &cow = arena.spawn("minecraft:cow", Vector3f(0.5f, 100.0f, 0.5f));
        cow.setRotation(Vector3f(0.0f, 0.0f, 0.0f));
        cow.setMotion(Vector3f(0.1f, 0.0f, 0.0f));
        cow.markMovementSynced();
        cow.setPosition(Vector3f(0.505f, 100.0f, 0.5f));
        cow.setRotation(Vector3f(2.0f, 1.5f, 0.0f));
        require(!cow.needsMovementSync(), "a move of half a hundredth and a turn of 3 degrees were sent");
        cow.setMotion(Vector3f(0.0f, 0.0f, 0.0f));
        require(cow.needsMovementSync(), "a cow at rest kept the end of its way to itself");
        cow.setMotion(Vector3f(0.1f, 0.0f, 0.0f));
        cow.setRotation(Vector3f(2.0f, 1.5f, 1.5f));
        require(cow.needsMovementSync(), "a turn of 5 degrees, the head counted, was not sent");
        cow.setRotation(Vector3f(0.0f, 0.0f, 0.0f));
        cow.setPosition(Vector3f(0.52f, 100.0f, 0.5f));
        require(cow.needsMovementSync(), "a move of two hundredths was not sent");

        cow.markMovementSynced();
        require(!cow.needsMovementSync() && !cow.hasTeleported(), "a move sent was still owed");
        cow.teleport(cow.getPosition());
        require(cow.needsMovementSync() && cow.hasTeleported(), "a teleport on the spot was not sent as one");
        arena.mOwner.broadcastActorMove(cow);
        require(!cow.needsMovementSync() && !cow.hasTeleported(), "a teleport was sent twice");

        cow.updateMovingFlag();
        require(!cow.getFlags().get(ActorFlag::Moving), "a cow teleported on the spot counts as moving");
        cow.setPosition(Vector3f(0.55f, 100.0f, 0.5f));
        cow.updateMovingFlag();
        require(!cow.getFlags().get(ActorFlag::Moving), "3 hundredths of a block in a tick count as moving");
        cow.setPosition(Vector3f(0.6f, 100.0f, 0.5f));
        cow.updateMovingFlag();
        require(cow.getFlags().get(ActorFlag::Moving), "a walking cow does not count as moving");
        cow.updateMovingFlag();
        require(!cow.getFlags().get(ActorFlag::Moving), "a cow that stopped still counts as moving");
    }

    void mobsWaitForTheirChunk(const std::filesystem::path &directory) {
        Arena arena(directory);
        MobActor &cow = arena.spawn("minecraft:cow", Vector3f(0.5f, 100.0f, 0.5f));
        const Vector3f away(4000.5f, 100.0f, 4000.5f);
        require(!arena.mLevel->isChunkResident(250, 250), "the chunk far away is loaded");
        cow.setPosition(away);
        cow.setOnGround(false);
        ActorMovementSystem::tick(arena.mOwner, cow);
        require(cow.getPosition() == away, "a mob fell through a chunk that is not loaded");
        cow.setPosition(Vector3f(0.5f, 100.0f, 0.5f));
        cow.setMotion(Vector3f(0.0f, -0.5f, 0.0f));
        ActorMovementSystem::tick(arena.mOwner, cow);
        require(cow.getPosition().y < 100.0f, "a mob in a loaded chunk did not fall");
    }

    void changedAttributesAreOwed(const std::filesystem::path &directory) {
        Arena arena(directory);
        MobActor &cow = arena.spawn("minecraft:cow", Vector3f(0.5f, 100.0f, 0.5f));
        cow.getAttributes().takeChanged();
        cow.setHealth(cow.getHealth());
        require(!cow.getAttributes().takeChanged(), "the same health was owed to the viewers");
        cow.setHealth(cow.getHealth() - 1.0f);
        require(cow.getAttributes().takeChanged() && !cow.getAttributes().takeChanged(),
                "a lost health point was not owed once");
        cow.setHealth(3.0f);
        cow.setMaxHealth(2.0f);
        require(cow.getHealth() == 2.0f, "a lower maximum did not bring the health down with it");
    }

    void portalsWaitForPlayersOnly(const std::filesystem::path &directory) {
        Arena arena(directory);
        MobActor &cow = arena.spawn("minecraft:cow", Vector3f(0.5f, 100.0f, 0.5f));
        const NetworkIdentifier id("traveller", 9100);
        ServerPlayer player(id, 9100);
        require(cow.getPortalWaitTime() == 0 && player.getPortalWaitTime() == 80, "a portal kept a cow waiting");
        player.setGameType((int32_t) GameType::Creative);
        require(player.getPortalWaitTime() == 0, "a portal kept a creative player waiting");

        cow.restartPortalCooldown();
        player.restartPortalCooldown();
        require(cow.getPortalCooldown() == 299 && player.getPortalCooldown() == 9,
                "a player and a cow did not get their own portal cooldown");
        player.setPortalTicks(6);
        player.tickOutsidePortal();
        require(player.getPortalTicks() == 2 && player.getPortalCooldown() == 8, "a tick out of a portal counted wrong");
        player.tickOutsidePortal();
        require(player.getPortalTicks() == 0, "the time spent in a portal went below zero");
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
            require(!cow.getLevelEntity().all_of<SpawnActorComponent>(),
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
                require(timers(restored) == std::vector<int32_t>{1, -1, -1},
                        "the first tick discarded the saved countdowns");
            }

            const auto state = cow.getLevelEntity().get<SpawnActorComponent>().mState;
            {
                Level temporary("entity-spawner-transfer", 1);
                temporary.setWorldId(level.getWorldId());
                cow.moveToLevel(temporary);
                ServerTickProbe::advance(owner);
                cow.tick(owner);
                require(cow.getLevelEntity().get<SpawnActorComponent>().mState == state
                                && timers(cow) == std::vector<int32_t>{1, -1, -1},
                        "a level transfer restarted or relocated the live countdowns");
                require(cow.hasComponentGroup("dropped_mark") && !cow.hasComponentGroup("blocked_mark"),
                        "the due item timers did not apply their filters and single-use rules");
            }
            require(!cow.getLevelEntity(), "level teardown left the spawner attached");
            cow.moveToLevel(level);

            Level destination("entity-spawner-callback", 1);
            destination.setWorldId(level.getWorldId());
            auto &spawnSignal = owner.getEventBus().before().mActorSpawn;
            const uint32_t subscription = spawnSignal.subscribe([&](ActorSpawnBeforeEvent &) { cow.moveToLevel(destination); });
            ServerTickProbe::advance(owner);
            cow.tick(owner);
            spawnSignal.unsubscribe(subscription);
            require(cow.getLevelEntity().registry() == &destination.getActorRegistry()
                            && cow.getLevelEntity().get<SpawnActorComponent>().mState == state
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

    void areaAttackOutlivesAWorldChange(const std::filesystem::path &directory) {
        Arena arena(directory);
        auto &owner = arena.mOwner;
        const Vector3f at(0.5f, 100.0f, 0.5f);
        MobActor &attacker = arena.spawn("minecraft:cow", at);
        MobActor &left = arena.spawn("minecraft:pig", at);
        MobActor &right = arena.spawn("minecraft:pig", at);
        attacker.startDefinition(owner);
        require(attacker.giveComponent("minecraft:area_attack",
                                       R"({"damage_range": 1.0, "damage_per_tick": 2, "damage_cooldown": 1.0})"),
                "the cow refused the area attack");
        const float health = left.getHealth();

        Level destination("area-attack-callback", 1);
        destination.setWorldId(arena.mLevel->getWorldId());
        auto &damage = owner.getEventBus().before().mActorDamage;
        const uint32_t subscription =
                damage.subscribe([&](ActorDamageBeforeEvent &) { attacker.moveToLevel(destination); });
        attacker.tick(owner);
        damage.unsubscribe(subscription);
        require(attacker.getLevelEntity().registry() == &destination.getActorRegistry()
                        && left.getHealth() == health - 2.0f && right.getHealth() == health - 2.0f
                        && attacker.getLevelEntity().get<AreaAttackComponent>().mCooldowns.size() == 2,
                "an attacker moved by its first hit lost its other target or its cooldowns");

        attacker.moveToLevel(*arena.mLevel);
        attacker.setPosition(at);
        left.setNoDamageTicks(0);
        attacker.tick(owner);
        require(left.getHealth() == health - 2.0f, "the area attack hit again before its cooldown");
        require(attacker.takeComponentBack("minecraft:area_attack"), "the cow kept the area attack");
        attacker.tick(owner);
        require(!attacker.getLevelEntity().all_of<AreaAttackComponent>(), "a lost area attack kept its state");
    }

    void fuseBurnsOnAcrossAWorldChange(const std::filesystem::path &directory) {
        Arena arena(directory);
        MobActor &cow = arena.spawn("minecraft:cow", Vector3f(0.5f, 100.0f, 0.5f));
        cow.startDefinition(arena.mOwner);
        cow.tick(arena.mOwner);
        require(!cow.getLevelEntity().all_of<ExplodeComponent>(), "a mob without a fuse holds one");
        require(cow.giveComponent("minecraft:explode", R"({"fuse_length": 0.25, "fuse_lit": true, "power": 0})"),
                "the cow refused the fuse");

        Level other("fuse-transfer", 1);
        other.setWorldId(arena.mLevel->getWorldId());
        int32_t ticks = 0;
        for (; ticks < 2; ++ticks)
            cow.tick(arena.mOwner);
        cow.moveToLevel(other);
        cow.moveToLevel(*arena.mLevel);
        for (; ticks < 20 && !cow.isExpired(); ++ticks)
            cow.tick(arena.mOwner);
        require(ticks == 6, "a fuse of 5 ticks did not explode on the sixth across a world change");
    }

    void traderLeadsItsLlamas(const std::filesystem::path &directory) {
        Arena arena(directory);
        MobActor &trader = arena.spawn("minecraft:wandering_trader", Vector3f(0.5f, 100.0f, 0.5f));
        trader.tick(arena.mOwner);
        int32_t led = 0;
        for (const auto &entry: arena.mOwner.getActors()) {
            const auto *llama = dynamic_cast<const MobActor *>(entry.second.get());
            if (llama != nullptr && llama->getTypeId() == "minecraft:trader_llama"
                && llama->getLeash().getHolderId() == trader.getUniqueId())
                ++led;
        }
        require(led == 2, "the wandering trader does not lead two llamas");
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
        lightningSwitchesMooshroomsOnce(directory);
        allayCollectsAndReturnsMatchingItems(directory);
        mobsGoForTheNearestItemTheyWant(directory);
        mobsStayWithTheGearTheyPickUp(directory);
        oneWeaponInFourDrops(directory);
        theLastHitClaimsTheRewards(directory);
        dancingAllaysDuplicateOnce(directory);
        dolphinSurfacesForBreath(directory);
        dolphinFollowsSwimmers(directory);
        dolphinBreachesAtAnOpenSurface(directory);
        dolphinGuidesToNearbyTreasure(directory);
        axolotlPlaysDeadAfterAllowedDamage(directory);
        foxCarriesItemsAndEatsFood(directory);
        pandaSneezeStartlesNearbyPandas(directory);
        camelResumesSittingAfterReload(directory);
        foxPouncesAfterStalking(directory);
        foxNapsWhenSafe(directory);
        foxRaidsRipeBerriesWhenGriefingIsAllowed(directory);
        foxDefendsItsTrustedFeeder(directory);
        frogCroaksOnLand(directory);
        pandaSitsAndEatsItsSnack(directory);
        frogSwallowsPrey(directory);
        aquaticGoalsRunThroughTheRegistry(directory);
        turtleLaysOnSand(directory);
        moveToBlockRollsEachSampleOnce(directory);
        breedingMobsCanReachEggSitesFromUnderwater(directory);
        frogMovesOnlyToLandItCanReach(directory);
        pathSearchKeepsItsLimits(directory);
        mobPathsStopAtTheFollowRange(directory);
        pathSearchStopsAfterTheGamesNodeBudget(directory);
        pathSearchKeepsEveryNodeItReaches(directory);
        pathSearchHeadsForTheTarget(directory);
        pathsHoldEveryNode(directory);
        wideMobsWalkBetweenTheirBlocks(directory);
        pathsDropThreeBlocks(directory);
        pathsKeepOffWhatHurts(directory);
        pathsStopAtFences(directory);
        closedDoorsStopWhoCannotOpenThem(directory);
        frogBreedingEnablesEggLaying(directory);
        pandaRollsForwardInTimedBounces(directory);
        frogLaysOverSourceWater(directory);
        moveToBlockRepathsEveryHundredTicks(directory);
        walkersCutTheirCorners(directory);
        wideMobsAcceptPointsFromFarther(directory);
        swimmersCutStraightThroughWater(directory);
        stuckWalksEnd(directory);
        crowdsShareThePathSearches(directory);
        walkersTurnAndPickUpSpeed(directory);
        lazyPandaRestingPoses(directory);
        frogspawnHatches(directory);
        effectImmunity(directory);
        blockClimber(directory);
        drownedKnockback(directory);
        worriedPandaReactsToThunder(directory);
        mobKnockbackLift(directory);
        snifferContinuesAfterComponentChange(directory);
        breedablePackRules(directory);
        gravityFollowsTheDefinition(directory);
        turningKeepsTheHead(directory);
        bodyFollowsTheHead(directory);
        headFollowsTheBox(directory);
        boxesFollowTheDefinition(directory);
        smallMovesWait(directory);
        portalsWaitForPlayersOnly(directory);
        changedAttributesAreOwed(directory);
        mobsWaitForTheirChunk(directory);
        entitySpawnCountdownFollowsTheActor(directory);
        areaAttackOutlivesAWorldChange(directory);
        fuseBurnsOnAcrossAWorldChange(directory);
        traderLeadsItsLlamas(directory);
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
