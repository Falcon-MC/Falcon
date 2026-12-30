#include "Network/Handler/InventoryHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/ActorEventPacket.h"
#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/SetActorDataPacket.h"
#include "Server/ServerPaths.h"
#include "World/Actor/AI/Goal/BreedGoal.h"
#include "World/Actor/AI/Goal/OwnerTargetGoal.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Component/MountTamingComponent.h"
#include "World/Actor/Component/SitComponent.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Mob/Neutral/WolfActor.h"
#include "World/Actor/Movement/RideControlSystem.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/RideSystem.h"
#include "World/Item/MobBucket.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/Storage/Loot/LegacyItemMapper.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    const int32_t RED = 14;
    const int32_t ORANGE = 1;
    const int32_t YELLOW = 4;
    const int32_t LIME = 5;
    const int32_t BLUE = 11;

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    struct Arena {
        ServerNetworkHandler mOwner{"Taming", "", 1};
        Level &mLevel = mOwner.getWorlds().getDefault().getOverworld();
        std::vector<ActorEventPacket> mEvents;
        std::vector<SetActorDataPacket> mData;

        Arena() {
            require(mLevel.openStorage(ServerPaths::getRoot().string()), "could not open taming storage");
            for (int x = -1; x <= 1; ++x) {
                for (int z = -1; z <= 1; ++z)
                    mLevel.insertChunk(LevelChunk(x, z)).setPopulated(true);
            }
            mOwner.getNetworkHandler().setOutboundFilter([this](const NetworkIdentifier &, std::string &bytes) {
                ReadOnlyBinaryStream header(bytes);
                unsigned char sender = 0, recipient = 0;
                const auto type = Packet::peekId(header, sender, recipient);
                ReadOnlyBinaryStream body(bytes);
                if (type == MinecraftPacketIds::ActorEvent) {
                    ActorEventPacket packet;
                    packet.readHeader(body);
                    packet.read(body, mOwner.getCodecContext());
                    mEvents.push_back(packet);
                } else if (type == MinecraftPacketIds::SetActorData) {
                    SetActorDataPacket packet;
                    packet.readHeader(body);
                    packet.read(body, mOwner.getCodecContext());
                    mData.push_back(std::move(packet));
                }
                return false;
            });
        }

        ~Arena() {
            mOwner.getNetworkHandler().setOutboundFilter(nullptr);
        }

        ServerPlayer &player(uint64_t runtimeId) {
            const NetworkIdentifier id(std::to_string(runtimeId), runtimeId);
            auto &player = mOwner.getPlayers().try_emplace(id, id, runtimeId).first->second;
            player.getAttributes() = ActorAttributes::createPlayerDefaults();
            player.moveToLevel(mLevel);
            player.setPosition(Vector3f(1.5f, 100.0f, 0.5f));
            player.setLoginState(ServerPlayer::LoginState::Spawned);
            player.setGameType((int32_t) GameType::Survival);
            player.getInventoryManager().attach(&player, &mOwner);
            return player;
        }

        MobActor &spawn(const char *identifier, const char *event) {
            auto *mob = dynamic_cast<MobActor *>(mOwner.spawnActor(mLevel, identifier, Vector3f(0.5f, 100.0f, 0.5f),
                    [event](ServerActor &actor) {
                        static_cast<MobActor &>(actor).setSpawnEvent(event);
                    }));
            require(mob != nullptr, std::string(identifier) + " did not spawn");
            mob->startDefinition(mOwner);
            return *mob;
        }

        void hold(ServerPlayer &player, const char *item, int count) {
            player.getInventory().setSelectedSlot(0);
            player.getInventory().setItem(0, item == nullptr ? ItemStack::air() : mOwner.createItemStack(item, count));
        }

        int held(ServerPlayer &player) {
            const ItemStack &stack = player.getInventory().getItemInHand();
            return stack.isAir() ? 0 : stack.mCount;
        }

        // the use-on-entity transaction the client sends, through the wire format and the handler
        void interact(ServerPlayer &player, MobActor &mob) {
            InventoryTransactionPacket packet;
            packet.mTransactionType = InventoryTransactionType::ItemUseOnEntity;
            packet.mActionType = 0;
            packet.mRuntimeActorId = (int64_t) mob.getRuntimeId();
            packet.mHotbarSlot = player.getInventory().getSelectedSlot();
            packet.mItemInHand = player.getInventory().getItemInHand();
            packet.mPlayerPosition = player.getPosition();
            BinaryStream encoded;
            packet.write(encoded, mOwner.getCodecContext());
            ReadOnlyBinaryStream stream(encoded.getBuffer());
            InventoryTransactionPacket decoded;
            decoded.read(stream, mOwner.getCodecContext());
            InventoryHandler::handleTransaction(mOwner, player, decoded);
        }

        int events(const MobActor &mob, EntityEventType type) const {
            int count = 0;
            for (const ActorEventPacket &event: mEvents) {
                if (event.mRuntimeActorId == mob.getRuntimeId() && event.mEventId == (uint8_t) type)
                    ++count;
            }
            return count;
        }

        // the last color the viewers were sent for the mob, -1 for none
        int32_t sentColor(const MobActor &mob) const {
            int32_t color = -1;
            for (const SetActorDataPacket &packet: mData) {
                if ((uint64_t) packet.mRuntimeActorId != mob.getRuntimeId())
                    continue;
                for (const EntityDataEntry &entry: packet.mMetadata.mEntries) {
                    if (entry.mId == ActorFlags::COLOR_DATA_ID)
                        color = entry.mByteValue;
                }
            }
            return color;
        }

        // feeds the tame item until a roll succeeds: each failure is one smoke event, the success one heart event
        void tame(ServerPlayer &player, MobActor &mob, const char *item) {
            hold(player, item, 64);
            int attempts = 0;
            while (!mob.isTamed() && attempts < 64) {
                interact(player, mob);
                ++attempts;
            }
            require(mob.isTamed() && mob.isOwnedBy(player), std::string(item) + " never tamed the mob");
            require(held(player) == 64 - attempts, "each taming attempt did not take one item");
            require(events(mob, EntityEventType::TamingFailed) == attempts - 1, "failed attempts did not smoke");
            require(events(mob, EntityEventType::TamingSucceeded) == 1, "the success did not show hearts");
            require(mob.getFlags().get(ActorFlag::Tamed), "tamed flag is not set");
        }

        MobActor *babyOf(const MobActor &parent) {
            for (auto &entry: mOwner.getActors()) {
                auto *mob = dynamic_cast<MobActor *>(entry.second.get());
                if (mob != nullptr && mob->getParentRuntimeId() == parent.getRuntimeId())
                    return mob;
            }
            return nullptr;
        }
    };

    void wolfTaming() {
        Arena arena;
        ServerPlayer &player = arena.player(7001);
        MobActor &wolf = arena.spawn("minecraft:wolf", "minecraft:spawn_wild_adult");
        require(!wolf.isTamed() && wolf.getComponent("minecraft:tameable") != nullptr, "wild wolf is not tameable");

        arena.tame(player, wolf, "minecraft:bone");
        require(wolf.hasComponentGroup("minecraft:wolf_tame") && !wolf.hasComponentGroup("minecraft:wolf_wild"),
                "on_tame did not swap the wild group for the tame one");
        require(wolf.getColor() == RED, "a new tame wolf does not wear a red collar");

        // a tamed wolf no longer takes bones as a tame item: the click toggles sitting
        arena.hold(player, nullptr, 0);
        arena.interact(player, wolf);
        require(wolf.isSitting() && wolf.getFlags().get(ActorFlag::Sitting), "owner click did not sit the wolf");
        arena.interact(player, wolf);
        require(!wolf.isSitting() && !wolf.getFlags().get(ActorFlag::Sitting), "owner click did not stand the wolf");

        ServerPlayer &stranger = arena.player(7002);
        arena.hold(stranger, nullptr, 0);
        arena.interact(stranger, wolf);
        require(!wolf.isSitting(), "a stranger sat someone else's wolf");
    }

    void wolfCollar() {
        Arena arena;
        ServerPlayer &player = arena.player(7101);
        MobActor &wolf = arena.spawn("minecraft:wolf", "minecraft:spawn_wild_adult");
        arena.hold(player, "minecraft:blue_dye", 2);
        arena.interact(player, wolf);
        require(wolf.getColor() == 0 && arena.held(player) == 2, "a wild wolf took a dye");

        arena.tame(player, wolf, "minecraft:bone");
        arena.hold(player, "minecraft:blue_dye", 2);
        arena.interact(player, wolf);
        require(wolf.getColor() == BLUE && arena.sentColor(wolf) == BLUE, "the dye did not color the collar");
        require(arena.held(player) == 1 && !wolf.isSitting(), "the dye was not used up alone");

        arena.interact(player, wolf);
        require(arena.held(player) == 1, "a dye of the collar's own color was used up");

        player.setGameType((int32_t) GameType::Creative);
        arena.hold(player, "minecraft:lime_dye", 1);
        arena.interact(player, wolf);
        require(wolf.getColor() == LIME && arena.held(player) == 1, "creative dyeing did not keep the dye");
    }

    void wolfHealing() {
        Arena arena;
        ServerPlayer &player = arena.player(7201);
        MobActor &wolf = arena.spawn("minecraft:wolf", "minecraft:spawn_wild_adult");
        arena.tame(player, wolf, "minecraft:bone");

        const float max = wolf.getMaxHealth();
        wolf.setHealth(max - 7.0f);
        arena.hold(player, "minecraft:beef", 2);
        arena.interact(player, wolf);
        require(wolf.getHealth() == max - 1.0f && arena.held(player) == 1, "raw beef did not heal 6");
        require(!wolf.isInLove(), "a hurt wolf went into love instead of eating");

        arena.interact(player, wolf);
        require(wolf.getHealth() == max && arena.held(player) == 0, "the heal did not stop at the maximum");

        arena.hold(player, "minecraft:porkchop", 1);
        arena.interact(player, wolf);
        require(wolf.isInLove() && arena.held(player) == 0, "a full health wolf did not take the food for love");

        arena.hold(player, "minecraft:bone", 1);
        wolf.setHealth(max - 1.0f);
        arena.interact(player, wolf);
        require(wolf.getHealth() == max - 1.0f && arena.held(player) == 1, "a bone healed the wolf");
    }

    void wolfEatsMutton() {
        Arena arena;
        ServerPlayer &player = arena.player(7202);
        MobActor &wolf = arena.spawn("minecraft:wolf", "minecraft:spawn_wild_adult");
        arena.tame(player, wolf, "minecraft:bone");
        const float max = wolf.getMaxHealth();
        // 8 until the sensor raises it to 40, on the tick after the taming
        wolf.setHealth(max - 6.0f);
        arena.hold(player, "minecraft:mutton", 1);
        arena.interact(player, wolf);
        require(wolf.getHealth() == max - 2.0f && arena.held(player) == 0, "raw mutton did not heal 4");
        arena.hold(player, "minecraft:cooked_mutton", 2);
        arena.interact(player, wolf);
        require(wolf.getHealth() == max && arena.held(player) == 1, "cooked mutton did not heal up to the maximum");
        arena.interact(player, wolf);
        require(wolf.isInLove() && arena.held(player) == 0, "cooked mutton did not put the wolf in love");
    }

    void wolfBreeding() {
        Arena arena;
        ServerPlayer &player = arena.player(7301);
        MobActor &mother = arena.spawn("minecraft:wolf", "minecraft:spawn_wild_adult");
        MobActor &father = arena.spawn("minecraft:wolf", "minecraft:spawn_wild_adult");
        arena.tame(player, mother, "minecraft:bone");
        arena.tame(player, father, "minecraft:bone");
        arena.hold(player, "minecraft:yellow_dye", 1);
        arena.interact(player, father);
        require(mother.getColor() == RED && father.getColor() == YELLOW, "collars were not set up");

        for (MobActor *wolf: {&mother, &father}) {
            arena.hold(player, "minecraft:cooked_beef", 1);
            arena.interact(player, *wolf);
            require(wolf->isInLove(), "a full health tame wolf did not go into love");
        }

        BreedGoal sittingGoal(1.0f);
        arena.hold(player, nullptr, 0);
        arena.interact(player, mother);
        require(mother.isSitting() && !sittingGoal.canUse(arena.mOwner, mother), "a sitting wolf looked for a mate");
        arena.interact(player, mother);

        BreedGoal goal(1.0f);
        require(goal.canUse(arena.mOwner, mother), "the wolves did not find each other");
        goal.start(arena.mOwner, mother);
        for (int tick = 0; tick < 80 && arena.babyOf(mother) == nullptr; ++tick)
            goal.tick(arena.mOwner, mother);

        MobActor *puppy = arena.babyOf(mother);
        require(puppy != nullptr, "the wolves had no puppy");
        require(puppy->isOwnedBy(player) && puppy->getFlags().get(ActorFlag::Tamed),
                "the puppy of tamed wolves does not belong to their owner");
        require(puppy->hasComponentGroup("minecraft:wolf_tame") && puppy->hasComponentGroup("minecraft:wolf_baby"),
                "the puppy was not born tame");
        require(puppy->getColor() == ORANGE, "red and yellow collars did not mix into orange");
    }

    void setTemper(MobActor &mob, int32_t temper) {
        Tag data = mob.saveNbt();
        data.putInt("Temper", temper);
        mob.loadNbt(data);
    }

    // a rider stays three seconds on a wild horse: a temper of 0 always throws it off, one of 100 always keeps it
    void horseTaming() {
        Arena arena;
        ServerPlayer &player = arena.player(7361);
        MobActor &horse = arena.spawn("minecraft:horse", "minecraft:spawn_adult");
        setTemper(horse, 0);
        require(RideSystem::mount(arena.mOwner, player, horse, true), "the player did not mount the wild horse");
        for (int tick = 0; tick < 59; ++tick)
            horse.tick(arena.mOwner);
        require(player.isRiding(), "the horse made up its mind too early");
        horse.tick(arena.mOwner);
        require(!player.isRiding() && !horse.isTamed() && horse.saveNbt().getInt("Temper", 0) == 5,
                "a wild horse did not throw its rider off, or did not get calmer");
        require(horse.getFlags().get(ActorFlag::Rearing), "the horse did not rear");

        setTemper(horse, 100);
        require(RideSystem::mount(arena.mOwner, player, horse, true), "the player did not mount again");
        for (int tick = 0; tick < 60; ++tick)
            horse.tick(arena.mOwner);
        require(player.isRiding() && horse.isTamed() && horse.isOwnedBy(player), "a calm horse was not tamed");
    }

    void shearsCutLeads() {
        Arena arena;
        ServerPlayer &player = arena.player(7371);
        MobActor &horse = arena.spawn("minecraft:horse", "minecraft:spawn_adult");
        horse.getLeash().attach(arena.mOwner, horse, player.getUniqueId());
        require(horse.getLeash().isLeashed(), "the horse did not take the lead");
        arena.hold(player, "minecraft:shears", 1);
        arena.interact(player, horse);
        require(!horse.getLeash().isLeashed(), "shears did not cut the lead");
        require(player.getInventory().getItemInHand().mDamage == 1, "cutting a lead did not wear the shears");
    }

    // one click does one thing: wheat heals a hurt horse, and only adds temper to a healthy one
    void horseFeeding() {
        Arena arena;
        ServerPlayer &player = arena.player(7351);
        MobActor &horse = arena.spawn("minecraft:horse", "minecraft:spawn_adult");
        setTemper(horse, 0);
        const float max = horse.getMaxHealth();
        horse.setHealth(max - 5.0f);
        arena.hold(player, "minecraft:wheat", 2);
        arena.interact(player, horse);
        require(horse.getHealth() == max - 3.0f, "wheat did not heal the hurt horse by 2");
        require(horse.saveNbt().getInt("Temper", 0) == 0, "healing the horse also added temper");
        require(arena.held(player) == 1, "one feeding took more than one wheat");
        require(arena.events(horse, EntityEventType::EatingItem) == 1, "nobody saw the horse eat");

        horse.setHealth(max);
        arena.interact(player, horse);
        require(horse.saveNbt().getInt("Temper", 0) == 3 && arena.held(player) == 0,
                "a healthy horse did not take the wheat for its temper");
    }

    void axolotlInABucket() {
        Arena arena;
        ServerPlayer &player = arena.player(7391);
        MobActor &axolotl = arena.spawn("minecraft:axolotl", "minecraft:entity_spawned");
        const int32_t variant = axolotl.getVariant();
        arena.hold(player, "minecraft:bucket", 1);
        arena.interact(player, axolotl);
        const ItemStack bucket = player.getInventory().getItemInHand();
        require(axolotl.isExpired()
                        && bucket.mDefinition == arena.mOwner.createItemStack("minecraft:axolotl_bucket", 1).mDefinition,
                "an empty bucket did not catch the axolotl");

        MobBucket::release(arena.mOwner, arena.mLevel, Vector3i(0, 100, 0), bucket);
        const MobActor *released = nullptr;
        for (auto &entry: arena.mOwner.getActors()) {
            const auto *mob = dynamic_cast<const MobActor *>(entry.second.get());
            if (mob != nullptr && mob != &axolotl && mob->getTypeId() == "minecraft:axolotl")
                released = mob;
        }
        require(released != nullptr && released->getVariant() == variant && released->isPersistent(),
                "the bucket did not give the same axolotl back");
    }

    void pigFollowsCarrotOnAStick() {
        Arena arena;
        ServerPlayer &player = arena.player(7372);
        MobActor &pig = arena.spawn("minecraft:pig", "minecraft:spawn_adult");
        arena.hold(player, "minecraft:saddle", 1);
        arena.interact(player, pig);
        require(RideSystem::mount(arena.mOwner, player, pig, true), "could not mount the pig");
        arena.hold(player, "minecraft:carrot", 1);
        require(!RideControlSystem::tick(arena.mOwner, pig), "a plain carrot steered the pig");
        arena.hold(player, "minecraft:carrot_on_a_stick", 1);
        require(RideControlSystem::tick(arena.mOwner, pig), "the carrot on a stick did not steer the pig");
        require(RideControlSystem::tryBoost(arena.mOwner, player) && player.getInventory().getItemInHand().mDamage == 2,
                "boosting the pig did not wear the carrot on a stick");

        const auto &mapper = LegacyItemMapper::getInstance();
        require(mapper.resolveWithData("pack:carrotOnAStick") == "pack:carrotOnAStick"
                        && mapper.resolveWithData("minecraft:unknownItem") == "minecraft:unknownItem",
                "a name without a legacy mapping changed case");
    }

    void horseAndDonkeyHaveMule(const char *food) {
        Arena arena;
        ServerPlayer &player = arena.player(7371);
        MobActor &mother = arena.spawn("minecraft:horse", "minecraft:spawn_adult");
        MobActor &father = arena.spawn("minecraft:donkey", "minecraft:spawn_adult");
        mother.tameTo(arena.mOwner, player, "minecraft:tamemount", false);
        father.tameTo(arena.mOwner, player, "minecraft:tamemount", false);
        for (MobActor *parent: {&mother, &father}) {
            arena.hold(player, food, 1);
            parent->setHealth(parent->getMaxHealth());
            arena.interact(player, *parent);
            require(parent->isInLove() && arena.held(player) == 0,
                    std::string(food) + " did not put a tame mount in love");
        }

        BreedGoal goal(1.0f);
        require(goal.canUse(arena.mOwner, mother), "the horse did not look for the donkey");
        goal.start(arena.mOwner, mother);
        for (int tick = 0; tick < 60; ++tick)
            goal.tick(arena.mOwner, mother);
        const MobActor *foal = arena.babyOf(mother);
        require(foal != nullptr && foal->getTypeId() == "minecraft:mule", "a horse and a donkey had no mule");
        require(!mother.isInLove() && mother.saveNbt().getInt("BreedCooldown", 0) == 1200,
                "the parents do not wait a minute before they breed again");
    }

    // a foal takes the coat of one of its parents, or a random one now and then; hay ages it more than wheat
    void foalGrowth() {
        Arena arena;
        ServerPlayer &player = arena.player(7381);
        MobActor &foal = arena.spawn("minecraft:horse", "minecraft:entity_born");
        foal.setHealth(foal.getMaxHealth());
        arena.hold(player, "minecraft:hay_block", 1);
        arena.interact(player, foal);
        const int32_t aged = foal.saveNbt().getInt("AgeTicks", 0);
        require(aged == 3600, "hay did not age the foal by 15% of its twenty minutes");

        arena.hold(player, "minecraft:golden_dandelion", 2);
        arena.interact(player, foal);
        require(foal.saveNbt().getInt("AgeTicks", -1) == 0, "the golden dandelion did not start the growth over");
        foal.tick(arena.mOwner);
        require(foal.saveNbt().getInt("AgeTicks", -1) == 0, "a paused foal still grew");
        arena.interact(player, foal);
        foal.tick(arena.mOwner);
        require(foal.saveNbt().getInt("AgeTicks", -1) == 1 && arena.held(player) == 0,
                "a second golden dandelion did not let the foal grow again");
    }

    // horses set inherit_tamed false in minecraft:offspring: the foal of tamed parents stays wild
    void horseFoalStaysWild() {
        Arena arena;
        ServerPlayer &player = arena.player(7361);
        // tamemount sits in the wild group: a horse spawned tame has none to tame with
        MobActor &mother = arena.spawn("minecraft:horse", "minecraft:spawn_adult");
        MobActor &father = arena.spawn("minecraft:horse", "minecraft:spawn_adult");
        mother.tameTo(arena.mOwner, player, "minecraft:tamemount", false);
        father.tameTo(arena.mOwner, player, "minecraft:tamemount", false);
        require(mother.isOwnedBy(player) && father.isOwnedBy(player), "the parents were not tamed");

        MobActor &foal = arena.spawn("minecraft:horse", "minecraft:entity_born");
        foal.inheritOwner(arena.mOwner, mother, father);
        require(!foal.isTamed() && !foal.getFlags().get(ActorFlag::Tamed), "the foal of tamed horses was born owned");
    }

    void wolfDefendsOwner() {
        Arena arena;
        ServerPlayer &player = arena.player(7351);
        MobActor &wolf = arena.spawn("minecraft:wolf", "minecraft:spawn_wild_adult");
        arena.tame(player, wolf, "minecraft:bone");
        MobActor &sheep = arena.spawn("minecraft:sheep", "spawn_adult");
        sheep.setPosition(Vector3f(2.5f, 100.0f, 0.5f));
        arena.hold(player, nullptr, 0);
        // the goal skips the tick it last handled, 0 at first: the hit is put on the next tick
        player.recordAttacked(sheep.getRuntimeId(), arena.mOwner.getCurrentTick() + 1);

        OwnerTargetGoal goal(OwnerTargetGoal::Mode::OwnerHurt);
        arena.interact(player, wolf);
        require(wolf.isSitting() && !goal.canUse(arena.mOwner, wolf), "a sitting wolf joined its owner's fight");
        arena.interact(player, wolf);
        require(goal.canUse(arena.mOwner, wolf), "the wolf ignored what its owner hit");
        goal.start(arena.mOwner, wolf);
        require(wolf.getTarget(arena.mOwner) == &sheep, "the wolf did not target what its owner hit");
    }

    void wolfPersistence() {
        Arena arena;
        ServerPlayer &player = arena.player(7401);
        MobActor &wolf = arena.spawn("minecraft:wolf", "minecraft:spawn_wild_adult");
        arena.tame(player, wolf, "minecraft:bone");
        arena.hold(player, "minecraft:blue_dye", 1);
        arena.interact(player, wolf);
        arena.hold(player, nullptr, 0);
        arena.interact(player, wolf);

        const Tag saved = wolf.saveNbt();
        require(saved.getByte("Color", 0) == BLUE && saved.getByte("Sitting", 0) == 1
                && saved.getLong("OwnerNew", -1) == player.getUniqueId(), "the save lost the wolf's state");

        auto *loaded = dynamic_cast<MobActor *>(arena.mOwner.spawnActor(arena.mLevel, "minecraft:wolf",
                Vector3f(0.5f, 100.0f, 0.5f), [&saved](ServerActor &actor) { actor.loadNbt(saved); }));
        require(loaded != nullptr, "the saved wolf did not load");
        loaded->startDefinition(arena.mOwner);
        require(loaded->isOwnedBy(player) && loaded->isSitting() && loaded->getColor() == BLUE,
                "the loaded wolf lost its owner, sitting or collar");
        require(loaded->hasComponentGroup("minecraft:on_tame_collar_color") && loaded->getColor() == BLUE,
                "the collar group put the red collar back on load");
    }

    void legacyTamingRegistry() {
        Arena arena;
        ServerPlayer &player = arena.player(7451);
        player.setName("LegacyOwner");

        const MobActor &templateWolf = arena.spawn("minecraft:wolf", "minecraft:spawn_wild_adult");
        Tag legacy = templateWolf.saveNbt();
        legacy.putLong("UniqueID", 7452);
        legacy.putLong("OwnerNew", MobActor::NO_OWNER);
        legacy.putString("TamedBy", player.getName());
        legacy.putByte("Sitting", 1);
        legacy.putInt("Temper", 27);

        WolfActor wolf(7452, WolfActor::IDENTIFIER);
        wolf.getAttributes() = ActorAttributes::createActorDefaults();
        wolf.loadNbt(legacy);
        require(!wolf.getLevelEntity() && wolf.isTamed() && wolf.isSitting() && !wolf.isOwnedBy(player),
                "detached legacy tame data resolved the owner too early or lost its flags");
        require(wolf.saveNbt().getString("TamedBy", "") == player.getName(), "legacy save lost the pending owner name");
        wolf.setOwnerUniqueId(1234);

        entt::handle first;
        const SitComponent *sit;
        const MountTamingComponent *mountTaming;
        {
            WolfActor neighbour(7453, WolfActor::IDENTIFIER);
            neighbour.moveToLevel(arena.mLevel);
            wolf.moveToLevel(arena.mLevel);
            first = wolf.getLevelEntity();
            sit = &first.get<SitComponent>();
            mountTaming = &first.get<MountTamingComponent>();
        }
        require(&first.get<SitComponent>() == sit && &first.get<MountTamingComponent>() == mountTaming
                        && wolf.isTamed(),
                "removing another mob relocated the tame state");

        {
            Level other("taming-transfer", 1);
            other.setWorldId(arena.mLevel.getWorldId() + 1);
            wolf.moveToLevel(other);
            require(!first && wolf.getLevelEntity().registry() == &other.getActorRegistry()
                            && wolf.getOwnerUniqueId() == 1234,
                    "cross-world transfer lost the generic owner or left the old binding alive");
            const Tag pending = wolf.saveNbt();
            require(pending.getString("TamedBy", "") == player.getName()
                            && pending.getLong("OwnerNew", 0) == MobActor::NO_OWNER
                            && pending.getByte("Sitting", 0) == 1 && pending.getInt("Temper", 0) == 27,
                    "cross-world transfer lost legacy tame data or changed its OwnerNew precedence");
        }
        require(!wolf.getLevelEntity() && wolf.isSitting() && wolf.saveNbt().getString("TamedBy", "") == player.getName(),
                "destination teardown lost detached tame data");

        wolf.moveToLevel(arena.mLevel);
        wolf.tick(arena.mOwner);
        require(wolf.isOwnedBy(player) && wolf.getOwnerUniqueId() == 1234, "legacy owner resolution changed either owner");
        const Tag resolved = wolf.saveNbt();
        require(!resolved.contains("TamedBy") && resolved.getLong("OwnerNew", -1) == player.getUniqueId(),
                "the resolved tame owner did not replace the legacy name in the save");

        EntityDataMap metadata;
        wolf.fillSpawnMetadata(metadata);
        bool hasOwnerMetadata = false;
        for (const EntityDataEntry &entry: metadata.mEntries) {
            if (entry.mId == ActorFlags::OWNER_DATA_ID && entry.mFormat == EntityDataFormat::Long
                && entry.mLongValue == player.getUniqueId())
                hasOwnerMetadata = true;
        }
        require(hasOwnerMetadata, "spawn metadata did not use the tame owner");

        Tag oldOwnerless = Tag::ofCompound();
        oldOwnerless.putByte("IsTamed", 1);
        WolfActor ownerless(7454, WolfActor::IDENTIFIER);
        ownerless.loadNbt(oldOwnerless);
        require(ownerless.isTamed() && ownerless.getOwnerId() == MobActor::NO_OWNER
                        && ownerless.saveNbt().getByte("IsTamed", 0) == 1,
                "a detached ownerless tame was lost");
        ownerless.moveToLevel(arena.mLevel);
        require(ownerless.isTamed() && ownerless.getFlags().get(ActorFlag::Tamed),
                "attachment lost the legacy ownerless tame");

        oldOwnerless.putLong("OwnerNew", player.getUniqueId());
        oldOwnerless.putString("TamedBy", "StaleOwner");
        ownerless.loadNbt(oldOwnerless);
        require(ownerless.isOwnedBy(player) && !ownerless.saveNbt().contains("TamedBy"),
                "an attached load let a legacy name override a numeric tame owner");
    }

    void catTaming() {
        Arena arena;
        ServerPlayer &player = arena.player(7501);
        MobActor &cat = arena.spawn("minecraft:cat", "minecraft:spawn_wild_adult");
        arena.hold(player, "minecraft:bone", 1);
        arena.interact(player, cat);
        require(!cat.isTamed() && arena.held(player) == 1, "a bone tamed a cat");

        arena.tame(player, cat, "minecraft:cod");
        require(cat.hasComponentGroup("minecraft:cat_tame") && cat.getColor() == RED,
                "a new tame cat does not wear a red collar");

        arena.hold(player, "minecraft:lime_dye", 1);
        arena.interact(player, cat);
        require(cat.getColor() == LIME && arena.held(player) == 0, "the dye did not color the cat's collar");

        const float max = cat.getMaxHealth();
        cat.setHealth(max - 3.0f);
        arena.hold(player, "minecraft:salmon", 1);
        arena.interact(player, cat);
        require(cat.getHealth() == max - 1.0f && arena.held(player) == 0, "raw salmon did not heal the cat 2");

        arena.hold(player, nullptr, 0);
        arena.interact(player, cat);
        require(cat.isSitting(), "owner click did not sit the cat");

        MobActor &other = arena.spawn("minecraft:cat", "minecraft:spawn_wild_adult");
        arena.tame(player, other, "minecraft:salmon");
        BreedGoal goal(1.0f);
        cat.setHealth(max);
        for (MobActor *mob: {&cat, &other}) {
            arena.hold(player, "minecraft:cod", 1);
            arena.interact(player, *mob);
            require(mob->isInLove(), "a tame cat did not go into love");
        }
        require(goal.canUse(arena.mOwner, cat), "a sitting cat did not breed: its breedable allows sitting");
    }

    // a baby animal leaves nothing behind; a baby zombie and a grown animal keep their loot
    void babiesDropNothing() {
        Arena arena;
        ServerPlayer &player = arena.player(7390);
        const auto dropsOf = [&](MobActor &mob) {
            ServerNetworkHandler::DropCapture capture;
            ServerNetworkHandler::DropCapture *previous = arena.mOwner.setDropCapture(&capture);
            mob.kill(arena.mOwner, &player);
            arena.mOwner.setDropCapture(previous);
            require(mob.isDead(), "a mob did not die");
            return capture;
        };
        for (const char *animal: {"minecraft:cow", "minecraft:pig", "minecraft:chicken", "minecraft:sheep"}) {
            const auto dropped = dropsOf(arena.spawn(animal, "minecraft:entity_born"));
            require(dropped.mItems.empty() && dropped.mExperience == 0,
                    std::string("a baby left loot or experience: ") + animal);
        }
        const auto grown = dropsOf(arena.spawn("minecraft:cow", "minecraft:spawn_adult"));
        require(!grown.mItems.empty() && grown.mExperience > 0, "a grown cow left no loot or no experience");
        require(arena.spawn("minecraft:zombie", "minecraft:as_baby").getLootTable() != nullptr,
                "a baby zombie lost its loot");
    }
}

int main() {
    const std::filesystem::path originalRoot = ServerPaths::getRoot();
    const std::filesystem::path directory =
            std::filesystem::temp_directory_path()
            / ("falcon-taming-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        EntityDefinitions::initialize();
        wolfTaming();
        wolfCollar();
        wolfHealing();
        wolfEatsMutton();
        wolfBreeding();
        horseFeeding();
        horseTaming();
        shearsCutLeads();
        pigFollowsCarrotOnAStick();
        horseAndDonkeyHaveMule("minecraft:golden_carrot");
        horseAndDonkeyHaveMule("minecraft:enchanted_golden_apple");
        foalGrowth();
        axolotlInABucket();
        horseFoalStaysWild();
        wolfDefendsOwner();
        wolfPersistence();
        legacyTamingRegistry();
        catTaming();
        babiesDropNothing();
        std::cout << "taming checks passed\n";
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
