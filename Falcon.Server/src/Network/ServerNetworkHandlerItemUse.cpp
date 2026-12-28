#include "Network/ServerNetworkHandler.h"
#include "Network/ServerNetworkHandlerState.h"

#include "Server/PlayerAccess.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/Movement/RideControlSystem.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/Player/PlayerAchievements.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "Core/Event/GameEvents.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Item/Item.h"
#include "World/Item/ItemData.h"
#include "World/Item/EnchantmentData.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Item/ItemProperties.h"
#include "World/Item/PackShooter.h"
#include "World/Item/StringToItemParser.h"
#include "World/Item/VanillaItems.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/Handler/InventoryHandler.h"
#include "Protocol/Packets/ActorEventPacket.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "Server/PropertiesSettings.h"
#include "World/Level/Level.h"
#include "World/Level/Vibration/GameEvent.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <random>
#include <string>

namespace {
    const int64_t DEFAULT_USE_DURATION_TICKS = 32;
    // the client reports the end of a meal from its own clock: how early it can be, and how long the tick waits
    // for it before it ends the meal itself
    const int64_t CLIENT_USE_END_EARLY_TICKS = 3;
    const int64_t CLIENT_USE_END_WAIT_TICKS = 5;
    constexpr std::chrono::milliseconds TICK_TIME(50);
    const int64_t ITEM_USE_DEBOUNCE_TICKS = 4;
    // eating shows and sounds every fourth tick left, from this one on
    const int64_t EATING_EVENT_TICKS_LEFT = 25;
    const int64_t EATING_EVENT_INTERVAL_TICKS = 4;

    const Item *itemTypeOf(const ItemStack &item) {
        if (item.isAir() || item.mDefinition == nullptr)
            return nullptr;
        return VanillaItems::fromIdentifier(item.mDefinition->getIdentifier());
    }

    const FoodItemComponent *findFoodComponent(const ItemStack &item) {
        if (item.isAir() || item.mDefinition == nullptr)
            return nullptr;

        const ItemComponents &components = ItemDataTable::getComponents(item.mDefinition->getIdentifier());
        const FoodItemComponent *food = components.get<FoodItemComponent>();
        if (food == nullptr || !food->isEdible())
            return nullptr;

        return food;
    }

    const CustomItemDefinition *customItemOf(const ItemStack &item) {
        if (item.isAir() || item.mDefinition == nullptr || !item.mDefinition->isComponentBased())
            return nullptr;

        return CustomContentRegistry::getInstance().findItem(item.mDefinition->getIdentifier());
    }

    const CustomItemDefinition *customFood(const ItemStack &item) {
        const auto *definition = customItemOf(item);
        return definition != nullptr && definition->mIsFood ? definition : nullptr;
    }

    bool isSilentFood(const ItemStack &item) {
        const auto *food = customFood(item);
        return food != nullptr && food->mSilentFood;
    }

    bool isConsumable(const ItemStack &item) {
        if (findFoodComponent(item) != nullptr || customFood(item) != nullptr)
            return true;

        const Item *itemType = itemTypeOf(item);
        return itemType != nullptr && itemType->isConsumable();
    }

    bool eatsInCreative(const ServerPlayer &player, const PropertiesSettings &properties) {
        return player.isCreative() || (player.getGameType() == (int32_t) GameType::Default
                                       && properties.getGameType() == GameType::Creative);
    }

    bool canConsume(const ServerPlayer &player, const PropertiesSettings &properties, const ItemStack &item) {
        if (player.canEat() || eatsInCreative(player, properties) || properties.getDifficulty() == Difficulty::Peaceful)
            return true;

        if (const auto *food = customFood(item))
            return food->mCanAlwaysEat;

        const FoodItemComponent *food = findFoodComponent(item);
        return food == nullptr || food->canAlwaysEat();
    }

    std::string usingConvertsTo(const ItemStack &item) {
        const FoodItemComponent *food = findFoodComponent(item);
        std::string name = food == nullptr ? std::string() : food->getUsingConvertsTo();
        if (name.empty()) {
            const Item *itemType = itemTypeOf(item);
            name = itemType == nullptr ? std::string() : itemType->getUsingConvertsTo();
        }

        if (name.empty() || name.find(':') != std::string::npos)
            return name;
        return "minecraft:" + name;
    }

    // on a server short of 20 ticks a second the client is done long before the ticks are counted
    bool hasClientFinished(const ServerPlayer &player, int64_t currentTick) {
        const int64_t needed = ServerNetworkHandler::useDurationTicksFor(player.getItemUseItem())
                               - CLIENT_USE_END_EARLY_TICKS;
        return currentTick - player.getItemUseStartTick() >= needed || player.getItemUseTime() >= needed * TICK_TIME;
    }
}

int64_t ServerNetworkHandler::useDurationTicksFor(const ItemStack &item) {
    if (item.isAir() || item.mDefinition == nullptr)
        return DEFAULT_USE_DURATION_TICKS;

    const std::string &identifier = item.mDefinition->getIdentifier();
    const CustomItemDefinition *custom = CustomContentRegistry::getInstance().findItem(identifier);
    if (custom != nullptr && custom->mHasUseModifiers && custom->mUseDuration > 0.0f)
        return std::llround(custom->mUseDuration * 20.0f);

    const auto *modifiers = ItemDataTable::getComponents(identifier).get<UseModifiersItemComponent>();
    if (modifiers != nullptr && modifiers->getDuration() > 0.0f)
        return std::llround(modifiers->getDuration() * 20.0f);
    return DEFAULT_USE_DURATION_TICKS;
}

void ServerNetworkHandler::addEffect(Actor &actor, MobEffectId effect, int32_t amplifier, int32_t durationTicks) {
    MobEffectInstance instance;
    instance.mId = effect;
    instance.mAmplifier = amplifier;
    instance.mDuration = durationTicks;
    addEffect(actor, instance);
}

void ServerNetworkHandler::addEffect(Actor &actor, const MobEffectInstance &instance) {
    if (!actor.addEffect(instance) || !actor.isPlayer())
        return;

    EffectAddAfterEvent event(static_cast<ServerPlayer &>(actor), (int32_t) instance.mId, instance.mAmplifier,
                              instance.mDuration);
    mEventBus.after().mEffectAdd.emit(event);
}

bool ServerNetworkHandler::applyFood(ServerPlayer &player, const ItemStack &item) {
    if (const auto *food = customFood(item)) {
        const double saturation = (double) food->mNutrition * food->mSaturationModifier * 2.0;
        player.consumeFood(food->mNutrition, (float) std::clamp(saturation, 0.0, (double) player.getMaxFood()));
        return true;
    }

    const FoodItemComponent *food = findFoodComponent(item);
    if (food == nullptr)
        return false;

    player.consumeFood(food->getNutrition(), food->getSaturation());

    static std::mt19937 random(std::random_device{}());
    std::uniform_real_distribution<float> chance(0.0f, 1.0f);
    for (const FoodEffect &effect: food->getEffects()) {
        if (chance(random) < effect.mChance)
            addEffect(player, (MobEffectId) effect.mEffectId, effect.mAmplifier, effect.mDurationTicks);
    }
    for (const int32_t effect: food->getRemovedEffects())
        player.removeEffect((MobEffectId) effect);
    return true;
}

bool ServerNetworkHandler::_keepItemUse(ServerPlayer &player) {
    if (!player.getFlags().get(ActorFlag::UsingItem))
        return true;

    // the start tick belongs to the item that started the use: another one must not inherit its elapsed time
    const PlayerInventory &inventory = player.getInventory();
    const ItemStack &held = inventory.getItemInHand();
    const ItemStack used = player.getItemUseItem();
    const bool sameSource = player.isItemUseOffhand() ? inventory.isOffhandActive()
                                                      : !inventory.isOffhandActive()
                                                                && inventory.getSelectedSlot() == player.getItemUseSlot();
    if (sameSource && !held.isAir() && held.mDefinition == used.mDefinition)
        return true;

    // the client drops the use by itself too, and may already eat what it holds now
    _endItemUseFromClient(player);
    const int64_t left = useDurationTicksFor(used) - (mCurrentTick - player.getItemUseStartTick());
    mScriptEngine.onItemStopUse(player, used, left > 0 ? (int32_t) left : 0, false);
    return false;
}

void ServerNetworkHandler::_tickItemUse(ServerPlayer &player) {
    if (!player.isSpawned() || !player.getFlags().get(ActorFlag::UsingItem))
        return;
    // the use goes on with the hand that started it; the offhand slot syncs only once it is consumed
    ActiveHandScope hand(*this, player, player.isItemUseOffhand() ? HandSlot::OffHand : HandSlot::MainHand, false);
    if (!_keepItemUse(player))
        return;

    const int64_t itemUseTicks = mCurrentTick - player.getItemUseStartTick();
    const ItemStack &item = player.getInventory().getItemInHand();
    const bool consumable = isConsumable(item);
    const int64_t ticksLeft = consumable ? useDurationTicksFor(item) - itemUseTicks : 0;

    if (consumable && itemUseTicks > 0 && ticksLeft >= 0 && ticksLeft <= EATING_EVENT_TICKS_LEFT
        && ticksLeft % EATING_EVENT_INTERVAL_TICKS == 0 && item.mDefinition != nullptr) {
        if (!isSilentFood(item)) {
            const int32_t eventData = (int32_t) (((item.mDefinition->getRuntimeId() & 0xffff) << 16)
                                                 | (item.mDamage & 0xffff));
            _broadcastEntityEvent(player, (uint8_t) EntityEventType::EatingItem, eventData);
        }
        // the game posts eat with every eating event, whatever is consumed: potions too
        getLevelFor(player).postGameEvent(GameEvents::EAT, player.getEyePosition(), &player);
    }

    // ended here first, the flags sent would cut the next bite the client has already begun
    if (consumable && ticksLeft <= (player.isSimulated() ? 0 : -CLIENT_USE_END_WAIT_TICKS)) {
        hand.syncOnExit();
        _consumeHeldItem(player);
        return;
    }

    if (consumable || item.mDefinition == nullptr)
        return;

    const Item *itemType = VanillaItems::fromIdentifier(item.mDefinition->getIdentifier());
    if (itemType != nullptr)
        itemType->onUsingTick(*this, player, item, (int32_t) itemUseTicks);
}

void ServerNetworkHandler::_completeItemUse(ServerPlayer &player, int32_t itemId) {
    const auto &used = player.getItemUseItem().mDefinition;
    if (used != nullptr && static_cast<uint16_t>(itemId) == static_cast<uint16_t>(used->getRuntimeId()))
        _finishItemUse(player);
}

void ServerNetworkHandler::_finishItemUse(ServerPlayer &player) {
    if (!player.getFlags().get(ActorFlag::UsingItem) || !isConsumable(player.getItemUseItem())
        || !hasClientFinished(player, mCurrentTick))
        return;

    const ActiveHandScope hand(*this, player, player.isItemUseOffhand() ? HandSlot::OffHand : HandSlot::MainHand);
    if (_keepItemUse(player))
        _consumeHeldItem(player, true);
}

void ServerNetworkHandler::_beginItemUse(ServerPlayer &player, const ItemStack &item, bool clientStarted) {
    player.getFlags().set(ActorFlag::UsingItem, true);
    player.setItemUseStartTick(mCurrentTick);
    player.setItemUseSource(player.getInventory().getSelectedSlot(), item, player.getInventory().isOffhandActive());
    player.setItemUseClientStarted(clientStarted);
    if (clientStarted)
        player.setClientFlag(ActorFlag::UsingItem, true);
    _sendEntityData(player, clientStarted ? OwnFlags::WhenChanged : OwnFlags::Always);
}

void ServerNetworkHandler::_endItemUseFromClient(ServerPlayer &player) {
    player.getFlags().set(ActorFlag::UsingItem, false);
    player.setClientFlag(ActorFlag::UsingItem, false);
    _sendEntityData(player, player.isItemUseClientStarted() ? OwnFlags::WhenChanged : OwnFlags::Always);
}

int32_t ServerNetworkHandler::getItemUseTicksLeft(const ServerPlayer &player) const {
    const int64_t left = useDurationTicksFor(player.getInventory().getItemInHand())
                         - (mCurrentTick - player.getItemUseStartTick());
    return left > 0 ? (int32_t) left : 0;
}

void ServerNetworkHandler::emitItemUse(ServerPlayer &player) {
    const ItemStack &heldItem = player.getInventory().getItemInHand();
    if (heldItem.isAir() || heldItem.mDefinition == nullptr)
        return;

    if (mCurrentTick - player.getLastItemUseTick() < ITEM_USE_DEBOUNCE_TICKS)
        return;
    player.setLastItemUseTick(mCurrentTick);

    ItemUseAfterEvent useEvent(player, heldItem.mDefinition->getIdentifier());
    mEventBus.after().mItemUse.emit(useEvent);
    mScriptEngine.onItemUse(player);
}

void ServerNetworkHandler::startItemUse(ServerPlayer &player, const ItemStack &item, int32_t durationTicks,
                                        bool clientStarted) {
    _beginItemUse(player, item, clientStarted);
    mScriptEngine.onItemStartUse(player, item, durationTicks);
}

void ServerNetworkHandler::stopItemUse(ServerPlayer &player) {
    if (!player.getFlags().get(ActorFlag::UsingItem))
        return;

    player.getFlags().set(ActorFlag::UsingItem, false);
    _sendEntityData(player);
    mScriptEngine.onItemStopUse(player, player.getItemUseItem(), getItemUseTicksLeft(player), false);
}

bool ServerNetworkHandler::_equipHeldArmor(ServerPlayer &player, const Item &itemType) {
    const ArmorSlot slot = itemType.getArmorSlot();
    if (slot == ArmorSlot::None)
        return false;

    int armorSlot = PlayerInventory::ARMOR_HEAD;
    switch (slot) {
        case ArmorSlot::Head:
            armorSlot = PlayerInventory::ARMOR_HEAD;
            break;
        case ArmorSlot::Chest:
            armorSlot = PlayerInventory::ARMOR_TORSO;
            break;
        case ArmorSlot::Legs:
            armorSlot = PlayerInventory::ARMOR_LEGS;
            break;
        case ArmorSlot::Feet:
            armorSlot = PlayerInventory::ARMOR_FEET;
            break;
        default:
            return false;
    }

    PlayerInventory &inventory = player.getInventory();

    ItemStack worn = inventory.getArmor(armorSlot);
    ItemStack held = inventory.getItemInHand();

    if (ItemProperties::getLockMode(held) == ItemLockMode::LockInSlot
        || ItemProperties::getLockMode(worn) == ItemLockMode::LockInSlot)
        return false;

    if (!player.isCreative() && ItemEnchantments::getLevel(worn, EnchantmentIds::BINDING) > 0)
        return false;

    const ItemStack before[PlayerInventory::ARMOR_SIZE] = {inventory.getArmor(0), inventory.getArmor(1),
                                                           inventory.getArmor(2), inventory.getArmor(3)};
    inventory.setArmor(armorSlot, held);
    inventory.setItemInHand(std::move(worn));

    player.getInventoryManager().syncContents(InventoryManager::InventoryId::Armor);
    player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, inventory.getSelectedSlot());
    InventoryHandler::sendArmorContent(*this, player);
    InventoryHandler::sendHeldItem(*this, player);

    playLevelSound(getLevelFor(player), LevelSoundEvent::ARMOR_EQUIP_GENERIC, player.getPosition(), "minecraft:player");
    PlayerAchievements::onArmorChanged(*this, player);
    EventSignal<PlayerArmorChangeAfterEvent> &armorChange = mEventBus.after().mPlayerArmorChange;
    if (armorChange.hasSubscribers()) {
        PlayerArmorChangeAfterEvent armorEvent(player, before);
        armorChange.emit(armorEvent);
    }
    return true;
}

void ServerNetworkHandler::_useHeldItem(ServerPlayer &player, bool heldRepeat) {
    if (player.isSpectator()) {
        player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory,
                                              player.getInventory().getSelectedSlot());
        return;
    }

    // Continuous uses advance in _tickItemUse. Only a new press starts another custom use.
    const ItemStack &initialItem = player.getInventory().getItemInHand();
    if (customItemOf(initialItem) != nullptr && (heldRepeat || player.hasItemCooldown(initialItem, mCurrentTick)))
        return;

    if (mScriptEngine.beforeItemUse(player)) {
        player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory,
                                              player.getInventory().getSelectedSlot());
        return;
    }

    // the slot can change and the new item be used before a tick notices that the last use is over
    if (player.isItemUseOffhand() == player.getInventory().isOffhandActive())
        _keepItemUse(player);

    const ItemStack &heldItem = player.getInventory().getItemInHand();
    EventSignal<PlayerItemUseBeforeEvent> &use = mEventBus.before().mPlayerItemUse;
    if (use.hasSubscribers()) {
        PlayerItemUseBeforeEvent useEvent(player, heldItem);
        use.emit(useEvent);
        if (useEvent.isCancelled()) {
            player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory,
                                                  player.getInventory().getSelectedSlot());
            return;
        }
    }

    emitItemUse(player);

    if (player.isRiding() && RideControlSystem::tryBoost(*this, player))
        return;

    // nothing of an item's category is used while it cools down
    if (player.hasItemCooldown(heldItem, mCurrentTick))
        return;

    if (!heldItem.isAir() && heldItem.mDefinition != nullptr) {
        const Item *itemType = VanillaItems::fromIdentifier(heldItem.mDefinition->getIdentifier());
        if (itemType != nullptr && _equipHeldArmor(player, *itemType))
            return;

        // a visitor eats, drinks and dresses: no bow, no throw, no fishing rod
        if (PlayerAccess::isVisitor(*this, player) && !isConsumable(heldItem)) {
            player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory,
                                                  player.getInventory().getSelectedSlot());
            return;
        }

        const CustomItemDefinition *pack = customItemOf(heldItem);
        int32_t drawDuration = 0;
        const PackShooter::Use packUse = pack == nullptr || player.getFlags().get(ActorFlag::UsingItem)
                                                 ? PackShooter::Use::None
                                                 : PackShooter::use(*this, player, *pack, drawDuration);
        if (packUse == PackShooter::Use::Done)
            return;
        if (packUse == PackShooter::Use::Drawing) {
            startItemUse(player, heldItem, drawDuration, true);
            return;
        }

        // a pack item is not in the item table: its wearable slot rides on the parsed item
        Item packItem;
        if (pack != nullptr && pack->mHasWearable
            && StringToItemParser::getInstance().parse(heldItem.mDefinition->getIdentifier(), packItem)
            && _equipHeldArmor(player, packItem))
            return;

        if (itemType != nullptr && itemType->onUse(*this, player, heldItem))
            return;

        if (itemType != nullptr && !player.getFlags().get(ActorFlag::UsingItem)
            && itemType->onStartUsing(*this, player, heldItem)) {
            const int32_t duration = itemType->getUseDuration(heldItem);
            startItemUse(player, heldItem, duration > 0 ? duration : (int32_t) useDurationTicksFor(heldItem), true);
            return;
        }
    }

    if (!isConsumable(heldItem))
        return;

    const Item *consumedType = itemTypeOf(heldItem);
    if (consumedType != nullptr && !consumedType->canConsume(*this, player, heldItem))
        return;

    if (player.isAwaitingConsumableRelease())
        return;

    const bool usingItem = player.getFlags().get(ActorFlag::UsingItem);

    if (!canConsume(player, getProperties(), heldItem)) {
        if (usingItem) {
            player.getFlags().set(ActorFlag::UsingItem, false);
            _sendEntityData(player);
            mScriptEngine.onItemStopUse(player, heldItem, getItemUseTicksLeft(player), false);
        }
        return;
    }

    if (usingItem)
        return;

    _beginItemUse(player, heldItem, true);

    if (heldItem.mDefinition != nullptr) {
        ItemStartUseAfterEvent event(player, heldItem.mDefinition->getIdentifier(),
                                     (int32_t) useDurationTicksFor(heldItem));
        mEventBus.after().mItemStartUse.emit(event);
    }
    mScriptEngine.onItemStartUse(player, heldItem, (int32_t) useDurationTicksFor(heldItem));
}

void ServerNetworkHandler::_consumeHeldItem(ServerPlayer &player, bool clientFinished) {
    _keepItemUse(player);
    const bool wasUsing = player.getFlags().get(ActorFlag::UsingItem);
    const int64_t heldTicks = mCurrentTick - player.getItemUseStartTick();

    PlayerInventory &inventory = player.getInventory();
    const int slot = inventory.getSelectedSlot();

    const ItemStack &heldItem = inventory.getItemInHand();
    const Item *itemType = itemTypeOf(heldItem);
    const bool consumable = isConsumable(heldItem);

    if (wasUsing && consumable && heldTicks < useDurationTicksFor(heldItem)
        && !(clientFinished && hasClientFinished(player, mCurrentTick)))
        return;

    if (wasUsing) {
        // even after the grace period the next start may still be on its way
        if (clientFinished || (consumable && player.isItemUseClientStarted())) {
            _endItemUseFromClient(player);
        } else {
            player.getFlags().set(ActorFlag::UsingItem, false);
            _sendEntityData(player);
        }
        mScriptEngine.onItemStopUse(player, heldItem, getItemUseTicksLeft(player), false);
    }

    if (!consumable)
        return;

    if (itemType != nullptr && !itemType->canConsume(*this, player, heldItem)) {
        player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, slot);
        return;
    }

    const ItemStack usedItem = heldItem;

    if (!wasUsing) {
        player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, slot);
        return;
    }

    if (!canConsume(player, getProperties(), usedItem)) {
        player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, slot);
        _sendAttributes(player);
        return;
    }

    EventSignal<PlayerItemConsumeBeforeEvent> &consume = mEventBus.before().mPlayerItemConsume;
    if (consume.hasSubscribers()) {
        PlayerItemConsumeBeforeEvent consumeEvent(player, usedItem);
        consume.emit(consumeEvent);
        if (consumeEvent.isCancelled()) {
            player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, slot);
            _sendAttributes(player);
            return;
        }
    }

    if (usedItem.mDefinition != nullptr) {
        const std::string identifier = usedItem.mDefinition->getIdentifier();
        ItemCompleteUseAfterEvent completeEvent(player, identifier, (int32_t) useDurationTicksFor(usedItem));
        mEventBus.after().mItemCompleteUse.emit(completeEvent);
    }

    const bool ate = applyFood(player, usedItem);

    // both ride publisher_use_time_depleted: food at priority 0 eats and fires onConsume,
    // custom onCompleteUse at priority 3 runs after
    mScriptEngine.onItemConsume(player, usedItem);
    mScriptEngine.onItemCompleteUse(player, usedItem);

    if (itemType != nullptr)
        itemType->onConsumed(*this, player, usedItem);

    if (ate && !isSilentFood(usedItem))
        playLevelSound(getLevelFor(player), LevelSoundEvent::BURP, player.getPosition());

    if (!ate || !eatsInCreative(player, getProperties())) {
        const std::string convertsTo = usingConvertsTo(usedItem);
        ItemStack container = convertsTo.empty() ? ItemStack::air() : createItemStack(convertsTo, 1);
        ItemStack remaining = inventory.getItemInHand();
        remaining.mCount -= 1;
        if (remaining.mCount <= 0) {
            remaining = std::move(container);
            container = ItemStack::air();
        }

        inventory.setItemInHand(std::move(remaining));
        InventoryManager &manager = player.getInventoryManager();
        manager.syncSlot(InventoryManager::InventoryId::Inventory, slot);
        if (!container.isAir()) {
            std::vector<int> touchedSlots;
            const int overflow = inventory.addItemPartial(container, touchedSlots);
            for (const int touched: touchedSlots)
                manager.syncSlot(InventoryManager::InventoryId::Inventory, touched);
            if (overflow > 0)
                dropItem(getLevelFor(player), player.getPosition(), container, Vector3f(),
                         ItemActor::DEFAULT_PICKUP_DELAY);
        }
    }

    player.startItemCooldown(usedItem, mCurrentTick);
    player.setAwaitingConsumableRelease();

    _sendAttributes(player);
}
