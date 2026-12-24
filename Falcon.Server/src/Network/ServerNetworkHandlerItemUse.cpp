#include "Network/ServerNetworkHandler.h"

#include "World/Actor/ActorFlags.h"
#include "World/Actor/Movement/RideControlSystem.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "Core/Event/GameEvents.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Item/Item.h"
#include "World/Item/EnchantedGoldenAppleItem.h"
#include "World/Item/GoldenAppleItem.h"
#include "World/Item/ItemData.h"
#include "World/Item/ItemNetworkIdTable.h"
#include "World/Item/ItemProperties.h"
#include "World/Item/PackShooter.h"
#include "World/Item/StringToItemParser.h"
#include "World/Item/VanillaItems.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/Handler/InventoryHandler.h"
#include "Protocol/Packets/ActorEventPacket.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "World/Level/Level.h"
#include "World/Level/Vibration/GameEvent.h"

#include <algorithm>
#include <cmath>
#include <random>
#include <string>

namespace {
    const int64_t DEFAULT_USE_DURATION_TICKS = 32;
    const int64_t EARLY_CONSUMABLE_RELEASE_BLOCK_TICKS = 10;
    const int64_t ITEM_USE_DEBOUNCE_TICKS = 4;
    // eating shows and sounds every fourth tick left, from this one on
    const int64_t EATING_EVENT_TICKS_LEFT = 25;
    const int64_t EATING_EVENT_INTERVAL_TICKS = 4;

    const Tag *vanillaComponents(const ItemStack &item) {
        if (item.isAir() || item.mDefinition == nullptr)
            return nullptr;

        const ItemNetworkIdEntry *entry = ItemNetworkIdTable::find(item.mDefinition->getIdentifier());
        return entry == nullptr ? nullptr : entry->mComponents.get("components");
    }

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

    const Tag *vanillaFood(const ItemStack &item) {
        const Tag *components = vanillaComponents(item);
        return components == nullptr ? nullptr : components->get("minecraft:food");
    }

    bool canAlwaysConsume(const ItemStack &item) {
        if (const auto *food = customFood(item))
            return food->mCanAlwaysEat;

        const FoodItemComponent *food = findFoodComponent(item);
        if (food == nullptr || food->canAlwaysEat())
            return true;

        const Tag *vanilla = vanillaFood(item);
        if (vanilla != nullptr && vanilla->getByte("can_always_eat", 0) != 0)
            return true;

        const Item *itemType = itemTypeOf(item);
        return itemType != nullptr && itemType->canAlwaysEat();
    }

    std::string usingConvertsTo(const ItemStack &item) {
        const Tag *food = vanillaFood(item);
        std::string name = food == nullptr ? std::string() : food->getString("using_converts_to");
        if (name.empty()) {
            const Item *itemType = itemTypeOf(item);
            name = itemType == nullptr ? std::string() : itemType->getUsingConvertsTo();
        }

        if (name.empty() || name.find(':') != std::string::npos)
            return name;
        return "minecraft:" + name;
    }

}

int64_t ServerNetworkHandler::useDurationTicksFor(const ItemStack &item) {
    if (!item.isAir() && item.mDefinition != nullptr) {
        const CustomItemDefinition *custom =
                CustomContentRegistry::getInstance().findItem(item.mDefinition->getIdentifier());
        if (custom != nullptr && custom->mHasUseModifiers && custom->mUseDuration > 0.0f)
            return std::llround(custom->mUseDuration * 20.0f);
    }

    const Tag *components = vanillaComponents(item);
    const Tag *duration = components == nullptr ? nullptr : components->get("minecraft:use_duration");
    if (duration != nullptr && duration->asInt() > 0)
        return duration->asInt();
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
    for (const FoodEffect &effect: food->getEffects())
        addEffect(player, (MobEffectId) effect.mEffectId, effect.mAmplifier, effect.mDurationTicks);

    const Tag *vanilla = vanillaFood(item);
    const Tag *effects = vanilla == nullptr ? nullptr : vanilla->get("effects");
    const Item *type = itemTypeOf(item);
    // golden apples apply their effects in onConsumed
    if (effects != nullptr && effects->isList() && dynamic_cast<const GoldenAppleItem *>(type) == nullptr
        && dynamic_cast<const EnchantedGoldenAppleItem *>(type) == nullptr) {
        static std::mt19937 random(std::random_device{}());
        std::uniform_real_distribution<float> chance(0.0f, 1.0f);
        for (const Tag &effect: effects->getList()) {
            const int32_t id = effect.getInt("id");
            const int32_t seconds = effect.getInt("duration");
            if (isKnownMobEffect(id) && seconds > 0 && chance(random) < effect.getFloat("chance", 1.0f))
                addEffect(player, (MobEffectId) id, effect.getInt("amplifier"), seconds * 20);
        }
    }

    // cured effects (poison for the honey bottle) come only from the vanilla components
    const Tag *removed = vanilla == nullptr ? nullptr : vanilla->get("remove_effects");
    if (removed != nullptr && removed->isList()) {
        for (const Tag &effect: removed->getList())
            player.removeEffect((MobEffectId) effect.asInt());
    }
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

    player.getFlags().set(ActorFlag::UsingItem, false);
    _sendEntityData(player);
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

    if (consumable && itemUseTicks > 0 && ticksLeft <= EATING_EVENT_TICKS_LEFT
        && ticksLeft % EATING_EVENT_INTERVAL_TICKS == 0 && item.mDefinition != nullptr) {
        if (!isSilentFood(item)) {
            const int32_t eventData = (int32_t) (((item.mDefinition->getRuntimeId() & 0xffff) << 16)
                                                 | (item.mDamage & 0xffff));
            _broadcastEntityEvent(player, (uint8_t) EntityEventType::EatingItem, eventData);
        }
        // the game posts eat with every eating event, whatever is consumed: potions too
        getLevelFor(player).postGameEvent(GameEvents::EAT, player.getEyePosition(), &player);
    }

    if (consumable && ticksLeft <= 0) {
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
    if (!player.getFlags().get(ActorFlag::UsingItem))
        return;
    const ActiveHandScope hand(*this, player, player.isItemUseOffhand() ? HandSlot::OffHand : HandSlot::MainHand);
    if (!_keepItemUse(player))
        return;

    const ItemStack &heldItem = player.getInventory().getItemInHand();
    const int64_t heldTicks = mCurrentTick - player.getItemUseStartTick();
    if (heldTicks < useDurationTicksFor(heldItem))
        return;

    if (heldItem.isAir() || heldItem.mDefinition == nullptr
        || static_cast<uint16_t>(itemId) != static_cast<uint16_t>(heldItem.mDefinition->getRuntimeId()))
        return;

    _consumeHeldItem(player);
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

void ServerNetworkHandler::startItemUse(ServerPlayer &player, const ItemStack &item, int32_t durationTicks) {
    player.getFlags().set(ActorFlag::UsingItem, true);
    player.setItemUseStartTick(mCurrentTick);
    player.setItemUseSource(player.getInventory().getSelectedSlot(), item, player.getInventory().isOffhandActive());
    _sendEntityData(player);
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

    const ItemStack before[PlayerInventory::ARMOR_SIZE] = {inventory.getArmor(0), inventory.getArmor(1),
                                                           inventory.getArmor(2), inventory.getArmor(3)};
    inventory.setArmor(armorSlot, held);
    inventory.setItemInHand(std::move(worn));

    player.getInventoryManager().syncContents(InventoryManager::InventoryId::Armor);
    player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, inventory.getSelectedSlot());
    InventoryHandler::sendArmorContent(*this, player);
    InventoryHandler::sendHeldItem(*this, player);

    playLevelSound(getLevelFor(player), LevelSoundEvent::ARMOR_EQUIP_GENERIC, player.getPosition(), "minecraft:player");
    EventSignal<PlayerArmorChangeAfterEvent> &armorChange = mEventBus.after().mPlayerArmorChange;
    if (armorChange.hasSubscribers()) {
        PlayerArmorChangeAfterEvent armorEvent(player, before);
        armorChange.emit(armorEvent);
    }
    return true;
}

void ServerNetworkHandler::_useHeldItem(ServerPlayer &player) {
    if (mScriptEngine.beforeItemUse(player)) {
        player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory,
                                              player.getInventory().getSelectedSlot());
        return;
    }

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

        const CustomItemDefinition *pack = customItemOf(heldItem);
        int32_t drawDuration = 0;
        const PackShooter::Use packUse = pack == nullptr || player.getFlags().get(ActorFlag::UsingItem)
                                                 ? PackShooter::Use::None
                                                 : PackShooter::use(*this, player, *pack, drawDuration);
        if (packUse == PackShooter::Use::Done)
            return;
        if (packUse == PackShooter::Use::Drawing) {
            startItemUse(player, heldItem, drawDuration);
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
            startItemUse(player, heldItem, duration > 0 ? duration : (int32_t) useDurationTicksFor(heldItem));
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

    if (mCurrentTick - player.getLastEarlyConsumableReleaseTick() < EARLY_CONSUMABLE_RELEASE_BLOCK_TICKS)
        return;

    const bool usingItem = player.getFlags().get(ActorFlag::UsingItem);

    if (!canAlwaysConsume(heldItem) && !player.canEat()) {
        if (usingItem) {
            player.getFlags().set(ActorFlag::UsingItem, false);
            _sendEntityData(player);
            mScriptEngine.onItemStopUse(player, heldItem, getItemUseTicksLeft(player), false);
        }
        return;
    }

    if (usingItem)
        return;

    player.getFlags().set(ActorFlag::UsingItem, true);
    player.setItemUseStartTick(mCurrentTick);
    player.setItemUseSource(player.getInventory().getSelectedSlot(), heldItem,
                            player.getInventory().isOffhandActive());
    _sendEntityData(player);

    if (heldItem.mDefinition != nullptr) {
        ItemStartUseAfterEvent event(player, heldItem.mDefinition->getIdentifier(),
                                     (int32_t) useDurationTicksFor(heldItem));
        mEventBus.after().mItemStartUse.emit(event);
    }
    mScriptEngine.onItemStartUse(player, heldItem, (int32_t) useDurationTicksFor(heldItem));
}

void ServerNetworkHandler::_consumeHeldItem(ServerPlayer &player) {
    _keepItemUse(player);
    const bool wasUsing = player.getFlags().get(ActorFlag::UsingItem);
    const int64_t heldTicks = mCurrentTick - player.getItemUseStartTick();

    PlayerInventory &inventory = player.getInventory();
    const int slot = inventory.getSelectedSlot();

    const ItemStack &heldItem = inventory.getItemInHand();
    const Item *itemType = itemTypeOf(heldItem);
    const bool consumable = isConsumable(heldItem);

    if (wasUsing && consumable && heldTicks < useDurationTicksFor(heldItem))
        return;

    if (wasUsing) {
        player.getFlags().set(ActorFlag::UsingItem, false);
        _sendEntityData(player);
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

    if (!canAlwaysConsume(usedItem) && !player.canEat()) {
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
            dropItem(getLevelFor(player), player.getPosition(), container, Vector3f(), ItemActor::DEFAULT_PICKUP_DELAY);
    }

    player.startItemCooldown(usedItem, mCurrentTick);
    player.setAwaitingConsumableRelease();

    _sendAttributes(player);
}
