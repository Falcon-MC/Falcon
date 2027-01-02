#include "Core/Event/EventBus.h"
#include "Core/Json/Json.h"
#include "Network/Handler/InventoryHandler.h"
#include "Network/Handler/MovementHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/ActorEventPacket.h"
#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/SetActorDataPacket.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/MobEffect.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/Projectile/FishingHookActor.h"
#include "World/Item/VanillaItems.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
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

    void checkFishingInput(ServerNetworkHandler &owner, ServerPlayer &player) {
        player.getInventory().setItemInHand(owner.createItemStack("minecraft:fishing_rod", 1));
        player.setLastChunkPosition(0, 0);
        PlayerAuthInputPacket input;
        input.mPosition = Vector3f(0.5f, 101.62f, 0.5f);
        input.mInputData = {(int32_t) PlayerAuthInputData::StartUsingItem};
        input.mHasItemUseTransaction = true;
        input.mItemUseTransaction.mActionType = 1;
        MovementHandler::handlePlayerAuthInput(owner, player.getNetworkIdentifier(), player, input);
        owner.tickActors();
        require(owner.getActors().size() == 1, "one rod input must leave one hook in flight");
        auto *hook = dynamic_cast<FishingHookActor *>(owner.getActors().begin()->second.get());
        require(hook != nullptr && hook->isOwnedBy(player), "the hook lost its angler");
        // the game also sends its start flag without a click, after a click that came in its own packet
        input.mHasItemUseTransaction = false;
        ++input.mTick;
        MovementHandler::handlePlayerAuthInput(owner, player.getNetworkIdentifier(), player, input);
        owner.tickActors();
        require(owner.getActors().size() == 1 && !hook->isExpired(), "a start flag without a click reeled the line");
        input.mHasItemUseTransaction = true;
        const Tag &rod = player.getInventory().getItemInHand().mTag;
        require(rod.isCompound() && rod.getLong("FishingHookId") == hook->getUniqueId(),
                "the rod does not name its hook: the client takes it away");
        const auto initial = hook->getLevelEntity();
        Level &level = owner.getLevelFor(*hook);
        {
            Level temporary("Fishing hook transfer", 1);
            temporary.setWorldId(level.getWorldId());
            hook->moveToLevel(temporary);
            require(!initial && hook->isOwnedBy(player), "a level transfer lost the angler of the hook");
        }
        require(!hook->getLevelEntity(), "destroying the temporary level kept the hook attached");
        hook->moveToLevel(level);
        require(hook->isOwnedBy(player) && !hook->isExpired() && !hook->shouldSave(),
                "reattachment lost the angler, ended the hook or made it persistent");

        ++input.mTick;
        input.mPlayerActions.emplace_back().mAction = PlayerActionType::StartUsingItem;
        MovementHandler::handlePlayerAuthInput(owner, player.getNetworkIdentifier(), player, input);
        owner.tickActors();
        require(owner.getActors().empty(), "one reel input must remove the hook without recasting");
        const Tag &reeled = player.getInventory().getItemInHand().mTag;
        require(!reeled.isCompound() || !reeled.contains("FishingHookId"), "the rod still names the hook it reeled in");
    }

    // the durability the rod loses tells what the hook met on its first tick: 3 for an actor
    void checkHookedActors(ServerNetworkHandler &owner, ServerPlayer &player) {
        player.getInventory().setItemInHand(owner.createItemStack("minecraft:fishing_rod", 1));
        player.setRotation(Vector3f());
        player.setMotion(Vector3f());
        Level &level = owner.getLevelFor(player);
        const auto reelIn = [&](const char *identifier) {
            const Vector3f feet = player.getPosition();
            const ServerActor *target =
                    owner.spawnActor(level, identifier, Vector3f(feet.x, feet.y + 1.3f, feet.z + 1.6f));
            auto *hook = dynamic_cast<FishingHookActor *>(owner.spawnActor(level, FishingHookActor::IDENTIFIER, feet));
            require(target != nullptr && hook != nullptr, "the hook or its catch did not spawn");
            hook->cast(owner, player);
            hook->tick(owner);
            const int32_t durability = hook->retrieve(owner, player);
            owner.removeActor(hook->getUniqueId());
            owner.removeActor(target->getUniqueId());
            return durability;
        };
        require(reelIn("minecraft:boat") == 3, "the hook flew past a boat");
        require(reelIn("minecraft:armor_stand") == 0, "the hook caught an armor stand");
    }

    // the UsingItem flag of each flags word sent while the action runs
    template<typename Action>
    std::vector<bool> usingItemSentBy(ServerNetworkHandler &owner, Action &&action, int *bites = nullptr) {
        std::vector<bool> usingItemSent;
        owner.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &, std::string &bytes) {
            ReadOnlyBinaryStream header(bytes);
            unsigned char sender = 0, recipient = 0;
            const auto type = Packet::peekId(header, sender, recipient);
            if (bites != nullptr && type == MinecraftPacketIds::ActorEvent) {
                ReadOnlyBinaryStream body(bytes);
                ActorEventPacket event;
                event.readHeader(body);
                event.read(body, owner.getCodecContext());
                if (event.mEventId == (uint8_t) EntityEventType::EatingItem)
                    ++*bites;
            }
            if (type != MinecraftPacketIds::SetActorData)
                return false;
            ReadOnlyBinaryStream body(bytes);
            SetActorDataPacket data;
            data.readHeader(body);
            data.read(body, owner.getCodecContext());
            for (const EntityDataEntry &entry: data.mMetadata.mEntries) {
                if (entry.mId == ActorFlags::FLAGS_DATA_ID)
                    usingItemSent.push_back(((entry.mLongValue >> (int) ActorFlag::UsingItem) & 1) != 0);
            }
            return false;
        });
        action();
        owner.getNetworkHandler().setOutboundFilter(nullptr);
        return usingItemSent;
    }

    // starting to eat ends a sprint in the same input: no flags sent for it may clear the use
    void checkSprintingEatInput(ServerNetworkHandler &owner, ServerPlayer &player) {
        player.getInventory().setItemInHand(owner.createItemStack("minecraft:golden_apple", 1));
        player.getFlags().set(ActorFlag::UsingItem, false);
        player.getFlags().set(ActorFlag::Sprinting, true);
        ServerTickProbe::advance(owner, 40);
        owner._sendEntityData(player);

        PlayerAuthInputPacket input;
        input.mTick = 100;
        input.mPosition = Vector3f(0.5f, 101.62f, 0.5f);
        input.mInputData = {(int32_t) PlayerAuthInputData::StopSprinting,
                            (int32_t) PlayerAuthInputData::StartUsingItem};
        input.mHasItemUseTransaction = true;
        input.mItemUseTransaction.mActionType = 1;
        const std::vector<bool> usingItemSent = usingItemSentBy(owner, [&] {
            MovementHandler::handlePlayerAuthInput(owner, player.getNetworkIdentifier(), player, input);
        });

        require(player.getFlags().get(ActorFlag::UsingItem), "the apple did not start being eaten while sprinting");
        require(!player.getFlags().get(ActorFlag::Sprinting), "the sprint survived StopSprinting");
        require(usingItemSent.empty(), "the client got back the flags it changed itself");
    }

    // the client eats on its own clock and may start again before the server has counted the last meal
    void checkEatingAgain(ServerNetworkHandler &owner, ServerPlayer &player) {
        PlayerInventory &inventory = player.getInventory();
        inventory.setItemInHand(owner.createItemStack("minecraft:golden_apple", 10));
        player.getFlags().set(ActorFlag::UsingItem, false);
        player.clearAwaitingConsumableRelease();
        owner._sendEntityData(player);

        PlayerAuthInputPacket start;
        start.mTick = 200;
        start.mPosition = Vector3f(0.5f, 101.62f, 0.5f);
        start.mInputData = {(int32_t) PlayerAuthInputData::StartUsingItem};
        start.mHasItemUseTransaction = true;
        start.mItemUseTransaction.mActionType = 1;
        const auto startEating = [&] {
            ++start.mTick;
            MovementHandler::handlePlayerAuthInput(owner, player.getNetworkIdentifier(), player, start);
        };
        InventoryTransactionPacket release;
        release.mTransactionType = InventoryTransactionType::ItemRelease;
        const auto stopEating = [&](bool finished) {
            release.mActionType = finished ? 1 : 0;
            InventoryHandler::handleTransaction(owner, player, release);
        };
        const auto isEating = [&] { return player.getFlags().get(ActorFlag::UsingItem); };
        const auto left = [&] { return inventory.getItemInHand().mCount; };

        const std::vector<bool> usingItemSent = usingItemSentBy(owner, [&] {
            startEating();
            require(isEating(), "the first apple did not start being eaten");
            ServerTickProbe::advance(owner, 10);
            stopEating(true);
            require(isEating() && left() == 10, "a report far too early ate the apple or ended the meal");

            ServerTickProbe::advance(owner, 20);
            stopEating(true);
            require(!isEating() && left() == 9, "a report two ticks early did not eat the apple");
            startEating();
            require(isEating(), "the second apple did not start being eaten");

            ServerTickProbe::advance(owner, 30);
            startEating();
            require(isEating() && left() == 8, "starting again did not end the last apple and start the next");

            ServerTickProbe::advance(owner, 12);
            stopEating(false);
            require(!isEating() && left() == 8, "letting go early ate the apple");
            ServerTickProbe::advance(owner, 1);
            startEating();
            require(isEating(), "eating again right after letting go was refused");
            owner.updatePlayerNameTag(player, "Archer");

            ServerTickProbe::advance(owner, 31);
            owner._tickItemUse(player);
            require(isEating() && left() == 8, "the server ended the meal a tick early");
            ServerTickProbe::advance(owner, 1);
            owner._tickItemUse(player);
            require(!isEating() && left() == 7, "a meal that ran its full time was not eaten at once");
        });
        require(usingItemSent.empty(), "the client got back the uses it started and ended itself");

        // another food started before a tick saw the slot change
        startEating();
        ServerTickProbe::advance(owner, 5);
        inventory.setItemInHand(owner.createItemStack("minecraft:enchanted_golden_apple", 1));
        startEating();
        require(isEating() && player.getItemUseItem().mDefinition == inventory.getItemInHand().mDefinition,
                "the food held now did not start being eaten");
        player.getFlags().set(ActorFlag::UsingItem, false);
    }

    void checkEatingWhenFull(ServerNetworkHandler &owner, ServerPlayer &player) {
        PlayerInventory &inventory = player.getInventory();
        inventory.setItemInHand(owner.createItemStack("minecraft:apple", 2));
        player.setFood(player.getMaxFood());
        player.setSaturation(0.0f);
        player.setGameType((int32_t) GameType::Survival);
        owner.setDifficulty("normal");
        player.clearAwaitingConsumableRelease();
        owner._useHeldItem(player);
        const auto eating = [&] { return player.getFlags().get(ActorFlag::UsingItem); };
        require(!eating(), "a full survival player started an ordinary apple");

        player.setGameType((int32_t) GameType::Creative);
        player.rememberSentChunk(0);
        owner._sendEntityData(player);
        PlayerAuthInputPacket input;
        input.mTick = 300;
        input.mPosition = Vector3f(0.5f, 101.62f, 0.5f);
        input.mInputData = {(int32_t) PlayerAuthInputData::StartUsingItem};
        input.mHasItemUseTransaction = true;
        input.mItemUseTransaction.mActionType = 1;
        const auto start = [&] {
            ++input.mTick;
            MovementHandler::handlePlayerAuthInput(owner, player.getNetworkIdentifier(), player, input);
        };
        int bites = 0;
        const auto flags = usingItemSentBy(owner, [&] {
            start();
            require(eating(), "a full creative player could not eat");
            for (int tick = 1; tick <= 64; ++tick) {
                ServerTickProbe::advance(owner, 1);
                owner._tickItemUse(player);
                if (tick == 32)
                    start();
            }
            require(!eating() && bites == 14, "holding use did not eat both apples or play their eating events");
            start();
            require(eating(), "a late start did not begin another apple");
            ServerTickProbe::advance(owner, 32);
            owner._completeItemUse(player, inventory.getItemInHand().mDefinition->getRuntimeId());
        }, &bites);
        require(flags.empty(), "the server echoed a creative meal's flags");
        require(!eating() && inventory.getItemInHand().mCount == 2 && player.getSaturation() > 0.0f,
                "creative eating spent an apple or gave no saturation");

        const auto holdsOne = [&](const char *identifier) {
            const ItemStack &held = inventory.getItemInHand();
            return held.mCount == 1 && held.mDefinition != nullptr && held.mDefinition->getIdentifier() == identifier;
        };
        const auto drinkHoney = [&] {
            inventory.setItemInHand(owner.createItemStack("minecraft:honey_bottle", 1));
            player.setFood(10.0f);
            owner.addEffect(player, MobEffectId::Poison, 0, 100);
            require(player.hasEffect(MobEffectId::Poison), "the player was not poisoned before drinking honey");
            start();
            ServerTickProbe::advance(owner, 40);
            owner._completeItemUse(player, inventory.getItemInHand().mDefinition->getRuntimeId());
            require(player.getFood() == 16.0f && !player.hasEffect(MobEffectId::Poison),
                    "honey did not feed the player and cure poison");
        };
        drinkHoney();
        require(holdsOne("minecraft:honey_bottle"),
                "creative drinking replaced the honey");
        player.setGameType((int32_t) GameType::Survival);
        owner.setDifficulty("peaceful");
        drinkHoney();
        require(holdsOne("minecraft:glass_bottle"),
                "peaceful drinking did not return the bottle");
        player.setFood(player.getMaxFood());
        inventory.setItemInHand(owner.createItemStack("minecraft:mushroom_stew", 1));
        start();
        require(eating(), "a full player could not eat stew on peaceful");
        ServerTickProbe::advance(owner, 32);
        owner._completeItemUse(player, inventory.getItemInHand().mDefinition->getRuntimeId());
        require(holdsOne("minecraft:bowl"),
                "peaceful eating did not return the bowl");
    }

    // a brush on a block is held like food: without the flag the client drops the brushing
    void checkBrushUse(ServerNetworkHandler &owner, ServerPlayer &player) {
        Level &level = owner.getLevelFor(player);
        const Vector3i position(1, 99, 0);
        level.setBlock(position, VanillaBlocks::fromIdentifier("minecraft:stone")->toBlockState(), false);
        player.getInventory().setItemInHand(owner.createItemStack("minecraft:brush", 1));
        player.getFlags().set(ActorFlag::UsingItem, false);
        const Item *brush = VanillaItems::fromIdentifier("minecraft:brush");
        require(brush != nullptr, "no brush item");
        require(brush->onUseOnBlock(owner, player, player.getInventory().getItemInHand(), position, 1,
                                    Vector3f(0.5f, 1.0f, 0.5f)),
                "the brush did not take the block");
        require(player.getFlags().get(ActorFlag::UsingItem), "brushing did not start an item use");
        require(player.getItemUseSlot() == player.getInventory().getSelectedSlot(), "the use lost its slot");
    }

    // the spyglass and the goat horn are held like food; the horn's use runs out after its duration
    void checkHeldUses(ServerNetworkHandler &owner, ServerPlayer &player) {
        player.getFlags().set(ActorFlag::UsingItem, false);
        player.getInventory().setItemInHand(owner.createItemStack("minecraft:spyglass", 1));
        owner._useHeldItem(player);
        require(player.getFlags().get(ActorFlag::UsingItem), "the spyglass did not start an item use");
        ServerTickProbe::advance(owner, 100);
        owner._tickItemUse(player);
        require(player.getFlags().get(ActorFlag::UsingItem), "the spyglass use ended on its own");

        player.getFlags().set(ActorFlag::UsingItem, false);
        player.getInventory().setItemInHand(owner.createItemStack("minecraft:goat_horn", 1));
        owner._useHeldItem(player);
        require(player.getFlags().get(ActorFlag::UsingItem), "the goat horn did not start an item use");
        ServerTickProbe::advance(owner, 19);
        owner._tickItemUse(player);
        require(player.getFlags().get(ActorFlag::UsingItem), "the toot ended early");
        ServerTickProbe::advance(owner, 1);
        owner._tickItemUse(player);
        require(!player.getFlags().get(ActorFlag::UsingItem), "the toot outlived its duration");
    }

    void checkFoodEffects(ServerNetworkHandler &owner, ServerPlayer &player, bool silent) {
        CustomItemDefinition food;
        food.mIdentifier = silent ? "test:silent_food" : "test:regular_food";
        const auto components = json::parse(silent ? R"({"minecraft:food":{"nutrition":2,"falcon:silent":true}})"
                                                   : R"({"minecraft:food":{"nutrition":2}})");
        require(components != nullptr, "invalid food components");
        CustomContentRegistry::readItemComponents(food, components.get());
        require(CustomContentRegistry::getInstance().registerItem(food, owner.getItemDefinitions()) != nullptr,
                "custom food did not register");

        player.getInventory().setItemInHand(owner.createItemStack(food.mIdentifier, 2));
        player.clearAwaitingConsumableRelease();
        player.rememberSentChunk(0);
        player.setFood(10.0f);
        bool eating = false;
        bool burp = false;
        owner.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &, std::string &bytes) {
            ReadOnlyBinaryStream header(bytes);
            unsigned char sender = 0, recipient = 0;
            const auto type = Packet::peekId(header, sender, recipient);
            ReadOnlyBinaryStream body(bytes);
            if (type == MinecraftPacketIds::ActorEvent) {
                ActorEventPacket packet;
                packet.readHeader(body);
                packet.read(body, owner.getCodecContext());
                eating |= packet.mEventId == (uint8_t) EntityEventType::EatingItem;
            } else if (type == MinecraftPacketIds::LevelSoundEvent) {
                LevelSoundEventPacket packet;
                packet.readHeader(body);
                packet.read(body, owner.getCodecContext());
                burp |= packet.mSound == LevelSoundEvent::BURP;
            }
            return false;
        });
        owner._useHeldItem(player);
        for (int tick = 0; tick < 40; ++tick) {
            ServerTickProbe::advance(owner, 1);
            owner._tickItemUse(player);
        }
        owner.getNetworkHandler().setOutboundFilter(nullptr);
        require(player.getFood() == 12.0f && player.getInventory().getItemInHand().mCount == 1,
                "custom food did not feed the player exactly once");
        require(eating == !silent, "unexpected eating particles or sound");
        require(burp == !silent, "unexpected burp behaviour");
    }

    void checkUseOutcomes(ServerNetworkHandler &owner, ServerPlayer &player) {
        auto &inventory = player.getInventory();
        auto &events = owner.getEventBus();
        player.setGameType((int32_t) GameType::Survival);
        owner.setDifficulty("normal");
        player.setFood(10.0f);
        player.clearAwaitingConsumableRelease();
        owner.stopItemUse(player);

        std::vector<std::string> trace;
        const auto started = events.after().mItemStartUse.subscribe([&](ItemStartUseAfterEvent &e) {
            require(e.mSource.getFlags().get(ActorFlag::UsingItem) && e.mUseDuration > 0,
                    "start notification preceded the use");
            trace.push_back("start:" + e.mItemIdentifier);
        });
        const auto completed = events.after().mItemCompleteUse.subscribe([&](ItemCompleteUseAfterEvent &e) {
            require(!e.mSource.getFlags().get(ActorFlag::UsingItem) && e.mUseDuration > 0,
                    "completion preceded the end of the use");
            if (e.mItemIdentifier == "minecraft:apple")
                require(e.mSource.getFood() > 10.0f && inventory.getItemInHand().isAir(),
                        "meal completion preceded nutrition or inventory consumption");
            if (e.mItemIdentifier == "minecraft:bow")
                require(inventory.getItem(9).mCount == 1 && e.mUseDuration == 20,
                        "bow completion preceded the shot or lost its draw duration");
            trace.push_back("complete:" + e.mItemIdentifier);
        });
        const auto used = events.after().mItemUse.subscribe([&](ItemUseAfterEvent &e) {
            if (e.mItemIdentifier == "minecraft:ender_pearl")
                require(e.mItemStack.mCount == 2 && inventory.getItemInHand().mCount == 1,
                        "pearl use lost its original stack or preceded consumption");
            trace.push_back("use:" + e.mItemIdentifier);
        });

        inventory.setItemInHand(ItemStack::air());
        owner._useHeldItem(player);
        inventory.setItemInHand(owner.createItemStack("minecraft:diamond_sword", 1));
        owner._useHeldItem(player);
        require(trace.empty(), "an empty hand or a sword click reported item use");

        inventory.setItemInHand(owner.createItemStack("minecraft:ender_pearl", 2));
        owner._useHeldItem(player);
        ServerTickProbe::advance(owner, 5);
        owner._useHeldItem(player);
        require(trace == std::vector<std::string>{"use:minecraft:ender_pearl"},
                "an ender pearl on cooldown reported a successful use");

        trace.clear();
        inventory.setItemInHand(owner.createItemStack("minecraft:apple", 1));
        owner._useHeldItem(player);
        require(trace == std::vector<std::string>{"start:minecraft:apple"}, "starting a meal reported completion");
        ServerTickProbe::advance(owner, player.getItemUseDuration());
        owner._completeItemUse(player, inventory.getItemInHand().mDefinition->getRuntimeId());
        require(trace == std::vector<std::string>{"start:minecraft:apple", "complete:minecraft:apple",
                                                  "use:minecraft:apple"},
                "the meal did not notify in start, complete, use order");

        trace.clear();
        const auto veto = events.before().mPlayerItemConsume.subscribe([](PlayerItemConsumeBeforeEvent &event) {
            event.cancel();
        });
        player.setFood(10.0f);
        player.clearAwaitingConsumableRelease();
        inventory.setItemInHand(owner.createItemStack("minecraft:apple", 1));
        owner._useHeldItem(player);
        ServerTickProbe::advance(owner, player.getItemUseDuration());
        owner._completeItemUse(player, inventory.getItemInHand().mDefinition->getRuntimeId());
        events.before().mPlayerItemConsume.unsubscribe(veto);
        require(trace == std::vector<std::string>{"start:minecraft:apple"} && player.getFood() == 10.0f
                        && inventory.getItemInHand().mCount == 1,
                "a cancelled meal changed food or inventory, or reported success");

        trace.clear();
        inventory.setItemInHand(owner.createItemStack("minecraft:bow", 1));
        inventory.setItem(9, owner.createItemStack("minecraft:arrow", 2));
        InventoryTransactionPacket release;
        release.mTransactionType = InventoryTransactionType::ItemRelease;
        release.mActionType = 0;
        owner._useHeldItem(player);
        ServerTickProbe::advance(owner, 1);
        InventoryHandler::handleTransaction(owner, player, release);
        require(trace == std::vector<std::string>{"start:minecraft:bow"}
                        && !player.getFlags().get(ActorFlag::UsingItem) && inventory.getItem(9).mCount == 2,
                "letting go too early completed a bow use");

        owner._useHeldItem(player);
        ServerTickProbe::advance(owner, 20);
        InventoryHandler::handleTransaction(owner, player, release);
        InventoryHandler::handleTransaction(owner, player, release);
        require(trace == std::vector<std::string>{"start:minecraft:bow", "start:minecraft:bow",
                                                  "complete:minecraft:bow", "use:minecraft:bow"},
                "a successful shot did not complete exactly once");

        events.after().mItemStartUse.unsubscribe(started);
        events.after().mItemCompleteUse.unsubscribe(completed);
        events.after().mItemUse.unsubscribe(used);
    }

    void checkFoodConversion(ServerNetworkHandler &owner, ServerPlayer &player) {
        CustomItemDefinition food;
        food.mIdentifier = "test:bottled_food";
        const auto components = json::parse(R"({
            "minecraft:food": {"nutrition": 2, "using_converts_to": {"name": "minecraft:glass_bottle"}},
            "minecraft:use_modifiers": {"use_duration": 1.6}
        })");
        CustomContentRegistry::readItemComponents(food, components.get());
        require(CustomContentRegistry::getInstance().registerItem(food, owner.getItemDefinitions()) != nullptr,
                "bottled food did not register");

        PlayerInventory &inventory = player.getInventory();
        const auto consume = [&](const std::string &identifier, int32_t count) {
            player.setFood(10.0f);
            player.clearAwaitingConsumableRelease();
            inventory.setItemInHand(owner.createItemStack(identifier, count));
            const int32_t runtimeId = inventory.getItemInHand().mDefinition->getRuntimeId();
            owner._useHeldItem(player);
            require(player.getItemUseDuration() > 0 && player.getFlags().get(ActorFlag::UsingItem),
                    "the bottled item did not start being consumed");
            ServerTickProbe::advance(owner, player.getItemUseDuration());
            owner._completeItemUse(player, runtimeId);
        };
        const auto isBottle = [](const ItemStack &stack) {
            return !stack.isAir() && stack.mDefinition->getIdentifier() == "minecraft:glass_bottle";
        };
        for (int slot = 0; slot < inventory.getContainerSize(); ++slot)
            inventory.setItem(slot, ItemStack::air());
        player.setGameType((int32_t) GameType::Survival);
        consume(food.mIdentifier, 1);
        require(isBottle(inventory.getItemInHand()) && inventory.getItemInHand().mCount == 1,
                "the last pack food did not leave a bottle in the hand");
        consume(food.mIdentifier, 2);
        int32_t bottles = 0;
        for (const ItemStack &stack: inventory.getContents()) {
            if (isBottle(stack))
                bottles += stack.mCount;
        }
        require(inventory.getItemInHand().mCount == 1
                        && inventory.getItemInHand().mDefinition->getIdentifier() == food.mIdentifier && bottles == 1,
                "eating from a stack did not keep the food and return exactly one bottle");

        for (int slot = 0; slot < inventory.getContainerSize(); ++slot)
            inventory.setItem(slot, owner.createItemStack("minecraft:cobblestone", 64));
        const size_t drops = owner.getItemEntities().size();
        consume(food.mIdentifier, 2);
        require(inventory.getItemInHand().mCount == 1 && owner.getItemEntities().size() == drops + 1
                        && isBottle(owner.getItemEntities().back()->getItem()),
                "a full inventory did not drop the pack food's bottle");

        consume("minecraft:honey_bottle", 1);
        require(isBottle(inventory.getItemInHand()), "honey stopped returning its bottle");
        player.setGameType((int32_t) GameType::Creative);
        consume(food.mIdentifier, 2);
        require(inventory.getItemInHand().mCount == 2
                        && inventory.getItemInHand().mDefinition->getIdentifier() == food.mIdentifier
                        && owner.getItemEntities().size() == drops + 1,
                "creative food consumption used an item or generated a bottle");
    }

    // a drawn bow switched for a golden apple must not hand the apple its elapsed time
    void run() {
        ServerNetworkHandler owner("Item use slot", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        level.insertChunk(LevelChunk(0, 0));
        NetworkIdentifier id;
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 3001).first->second;
        player.setName("Archer");
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(level);
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.setPosition(Vector3f(0.5f, 100.0f, 0.5f));

        PlayerInventory &inventory = player.getInventory();
        inventory.setItem(0, owner.createItemStack("minecraft:bow", 1));
        inventory.setItem(1, owner.createItemStack("minecraft:golden_apple", 2));
        inventory.setItem(9, owner.createItemStack("minecraft:arrow", 16));
        inventory.setSelectedSlot(0);

        owner._useHeldItem(player);
        require(player.getFlags().get(ActorFlag::UsingItem), "the bow did not start drawing");
        ServerTickProbe::advance(owner, 40);

        inventory.setSelectedSlot(1);
        owner._tickItemUse(player);
        require(!player.getFlags().get(ActorFlag::UsingItem), "the use survived the slot change");
        require(inventory.getItem(1).mCount == 2, "the apple was eaten with the bow's draw time");

        owner._completeItemUse(player, (int32_t) inventory.getItem(1).mDefinition->getRuntimeId());
        require(inventory.getItem(1).mCount == 2, "a completed use ate the apple without eating it");

        // a use that keeps its item still completes
        owner._useHeldItem(player);
        require(player.getFlags().get(ActorFlag::UsingItem), "the apple did not start being eaten");
        ServerTickProbe::advance(owner, 40);
        owner._tickItemUse(player);
        require(inventory.getItem(1).mCount == 1, "a full use of the apple did not eat it");
        checkFishingInput(owner, player);
        checkHookedActors(owner, player);
        checkSprintingEatInput(owner, player);
        checkEatingAgain(owner, player);
        checkBrushUse(owner, player);
        checkHeldUses(owner, player);
        checkFoodEffects(owner, player, true);
        checkFoodEffects(owner, player, false);
        checkEatingWhenFull(owner, player);
        checkUseOutcomes(owner, player);
        checkFoodConversion(owner, player);
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-item-use-slot-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        run();
    } catch (const std::exception &error) {
        std::clog << "Item use slot regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
