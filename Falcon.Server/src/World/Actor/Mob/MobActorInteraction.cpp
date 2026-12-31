#include "World/Actor/Mob/MobActor.h"

#include "Protocol/Packets/UpdateTradePacket.h"
#include "World/Actor/Misc/BalloonActor.h"
#include "Core/Color/DyeColor.h"
#include "Core/Event/EventBus.h"
#include "World/Actor/Component/BribeableComponent.h"
#include "World/Actor/Component/GiveableComponent.h"
#include "World/Actor/Component/JumpRidingScaleComponent.h"
#include "World/Actor/AI/Goal/BehaviorItems.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Definition/EntityEvents.h"
#include "World/Actor/Definition/EntityFilter.h"
#include "World/Actor/Mob/MobOffspring.h"
#include "World/Actor/RideSystem.h"
#include "World/Actor/Player/PlayerAchievements.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/Systems/CopperSystem.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Level/Storage/Loot/LegacyItemMapper.h"
#include "World/Level/Storage/Loot/LootItems.h"
#include "World/Level/Level.h"
#include "World/Level/Vibration/GameEvent.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/ActorEventPacket.h"
#include "Protocol/Packets/AnimatePacket.h"
#include "World/Item/BucketItem.h"
#include "World/Item/CraftingRecipeTable.h"
#include "World/Item/MobBucket.h"
#include "World/Item/SpawnEggItem.h"
#include "Scripting/ScriptEngine.h"
#include "World/Actor/Mob/MobActorHelpers.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <random>
#include <utility>

using namespace MobActorHelpers;

namespace {
    struct InteractParticle {
        const char *mType;
        int32_t mParticle;
    };

    const InteractParticle INTERACT_PARTICLES[] = {{"smoke", 5}, {"largeexplode", 16}};
    // not a particle of its own: the crumbs of the held item
    const char *const FOOD_PARTICLE = "food";
    // the level event that shows the particle its data names
    const int32_t PARTICLE_EVENT = 2009;
    const int32_t PAUSE_GROWTH_PARTICLE = 99;
    const int32_t RESET_GROWTH_PARTICLE = 100;
    const int32_t DYE_EVENT = 1065;

    struct CopperInteractEvent {
        const char *mName;
        int32_t mLevelEvent;
    };

    // the level events copper blocks use for the same action
    const CopperInteractEvent COPPER_INTERACT_EVENTS[] = {{"wax_on", CopperSystem::WAX_ON_EVENT},
                                                          {"wax_off", CopperSystem::WAX_OFF_EVENT},
                                                          {"scrape", CopperSystem::SCRAPE_EVENT}};

    const int32_t LOVE_TICKS = 600;
    // a bribed mob refuses more for ten seconds
    const int32_t BRIBE_TICKS = 200;
    const char *const SPAWN_EGG_INTERACTION_COMPONENT = "minecraft:spawn_egg_interaction";
    const char *const IS_DYEABLE_COMPONENT = "minecraft:is_dyeable";
    const char *const HEALABLE_COMPONENT = "minecraft:healable";
    const char *const DYE_SUFFIX = "_dye";
    const char *const LEASHABLE_COMPONENT = "minecraft:leashable";
    const char *const NAME_TAG_ITEM = "minecraft:name_tag";
    const char *const LEAD_ITEM = "minecraft:lead";
    const char *const ITEM_DISPLAY_TAG = "display";
    const char *const ITEM_DISPLAY_NAME_TAG = "Name";
    const char *const RIDEABLE_COMPONENT = "minecraft:rideable";
    const char *const TAMEMOUNT_COMPONENT = "minecraft:tamemount";
    const char *const PLAYER_FAMILY = "player";
    const char *const MAD_SOUND = "mad";
    const int32_t DEFAULT_TEMPER_ATTEMPT_MOD = 5;
    const int32_t TAMING_TICKS = 60;

    // the id over the damage: what the client reads in an eating event
    int32_t itemEventData(const ItemStack &item) {
        if (item.mDefinition == nullptr)
            return 0;
        return (int32_t) (((item.mDefinition->getRuntimeId() & 0xffff) << 16) | (item.mDamage & 0xffff));
    }

    // the name an anvil gave it, empty without one
    std::string itemNameOf(const ItemStack &item) {
        const Tag *display = item.mTag.isCompound() ? item.mTag.get(ITEM_DISPLAY_TAG) : nullptr;
        return display == nullptr || !display->isCompound()
                       ? std::string()
                       : display->getString(ITEM_DISPLAY_NAME_TAG, std::string());
    }
}

// one sound or a list of them, each played
void MobActor::playDefinitionSounds(ServerNetworkHandler &owner, const json::Value &sounds) {
    if (!sounds.isArray()) {
        playDefinitionSound(owner, sounds.string());
        return;
    }
    for (const std::unique_ptr<json::Value> &entry: sounds.mArray)
        playDefinitionSound(owner, entry->string());
}

// in the game's order: only the first interaction the mob has for the player happens
bool MobActor::onInteract(ServerNetworkHandler &owner, ServerPlayer &player) {
    const ItemStack held = player.getInventory().getItemInHand();
    if (_tryDye(owner, player, held) || ActorLeash::cutLeads(owner, player, *this) || _tryTieLeads(owner, player)
        || _tryInteract(owner, player)
        || _tryBucket(owner, player, held) || _tryTame(owner, player, held))
        return true;

    bool used = false;
    if (_tryHeal(owner, player, held, used)) {
        const json::Value *healable = getComponent(HEALABLE_COMPONENT);
        if (used)
            _eatFromHand(owner, player, held, healable == nullptr ? nullptr : healable->get("items"));
        return true;
    }

    if (_tryTrust(owner, player, held) || _tryFeedBaby(owner, player, held) || _tryBalloon(owner, player, held)
        || _tryStartLove(owner, player, held) || _tryBribe(owner, player, held) || _tryLeash(owner, player, held)
        || _tryNameTag(owner, player, held) || _trySpawnEggBaby(owner, player, held))
        return true;

    if (_tryFeedMount(owner, held, used)) {
        if (used)
            player.consumeOneHeldItem();
        return true;
    }
    if (_tryMount(owner, player) || _trySit(owner, player) || _tryGive(owner, player, held) || _tryTrade(owner, player))
        return true;

    return ServerActor::onInteract(owner, player);
}

// minecraft:spawn_egg_interaction: an egg of the mob's own kind used on it hatches a baby beside it
bool MobActor::_trySpawnEggBaby(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held) {
    if (held.isAir() || getComponent(SPAWN_EGG_INTERACTION_COMPONENT) == nullptr
        || SpawnEggItem::spawnedActorOf(held.mDefinition->getIdentifier()) != getIdentifier())
        return false;

    MobActor *baby = MobOffspring::create(owner, *this, *this, MobOffspring::babyTypeOf(*this, *this));
    if (baby == nullptr)
        return false;
    const std::string name = itemNameOf(held);
    if (!name.empty()) {
        baby->setNameTag(name);
        owner.sendActorNameTag(*baby);
        baby->_setFlag(owner, ActorFlag::CanShowName, true);
    }
    player.consumeOneHeldItem();
    return true;
}

bool MobActor::_tryTrade(ServerNetworkHandler &owner, ServerPlayer &player) {
    const json::Value *component = getComponent(MobEconomy::COMPONENT);
    if (component == nullptr)
        return false;
    const json::Value *showScreen = component->get("show_trade_screen");
    if ((showScreen != nullptr && !showScreen->boolean(true)) || !mEconomy.canTradeWith(owner, *this, player))
        return false;

    UpdateTradePacket packet;
    if (!mEconomy.startTrading(owner, *this, player, packet))
        return false;
    if (!player.getInventoryManager().openTrade(getUniqueId(), packet)) {
        mEconomy.stopTrading(owner, *this);
        return false;
    }
    return true;
}

bool MobActor::_tryNameTag(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held) {
    const json::Value *nameable = getComponent(NAMEABLE_COMPONENT);
    if (nameable == nullptr || held.mDefinition == nullptr || held.mDefinition->getIdentifier() != NAME_TAG_ITEM)
        return false;

    const json::Value *renaming = nameable->get("allow_name_tag_renaming");
    if (renaming != nullptr && !renaming->boolean(true))
        return false;

    const std::string name = itemNameOf(held);
    if (name.empty())
        return false;

    const std::string previous = getNameTag();
    setNameTag(name);
    owner.sendActorNameTag(*this);
    _setFlag(owner, ActorFlag::CanShowName, true);
    setPersistent(true);

    // a matching name action fires its event; any other name fires default_trigger
    const json::Value *trigger = nameable->get("default_trigger");
    const json::Value *actions = nameable->get("name_actions");
    if (actions != nullptr && actions->isArray()) {
        for (const std::unique_ptr<json::Value> &action: actions->mArray) {
            const json::Value *filter = action->get("name_filter");
            bool matches = filter != nullptr && filter->isString() && filter->mString == name;
            if (filter != nullptr && filter->isArray()) {
                for (const std::unique_ptr<json::Value> &entry: filter->mArray)
                    matches = matches || entry->string() == name;
            }
            if (matches) {
                trigger = action->get("on_named");
                break;
            }
        }
    }
    EntityEvents::fireTrigger(owner, *this, trigger, &player);

    player.consumeOneHeldItem();
    owner.getScriptEngine().onPlayerUseNameTag(player, *this, name, previous);
    return true;
}

const json::Value *MobActor::getLeashableComponent() const {
    return getComponent(LEASHABLE_COMPONENT);
}

const json::Value *MobActor::getLeashableToComponent() const {
    return getComponent("minecraft:leashable_to");
}

bool MobActor::_tryTieLeads(ServerNetworkHandler &owner, ServerPlayer &player) {
    return ActorLeash::tieHeldLeads(owner, player, *this);
}

bool MobActor::_tryLeash(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held) {
    if (getComponent(LEASHABLE_COMPONENT) == nullptr)
        return false;

    if (mLeash.isLeashed()) {
        if (mLeash.getHolderId() != player.getUniqueId())
            return false;

        mLeash.detach(owner, *this, !player.isCreative(), true);
        return true;
    }

    if (held.mDefinition == nullptr || held.mDefinition->getIdentifier() != LEAD_ITEM)
        return false;

    mLeash.attach(owner, *this, player.getUniqueId());
    player.consumeOneHeldItem();
    return true;
}

// Education Edition's balloon ties on as a lead does
bool MobActor::_tryBalloon(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held) {
    if (held.mDefinition == nullptr || held.mDefinition->getIdentifier() != BalloonActor::ITEM)
        return false;
    if (!BalloonActor::tieTo(owner, *this, held))
        return false;
    player.consumeOneHeldItem();
    return true;
}

bool MobActor::_tryFeedMount(ServerNetworkHandler &owner, const ItemStack &held, bool &used) {
    const json::Value *tamemount = getComponent(TAMEMOUNT_COMPONENT);
    if (tamemount == nullptr || held.isAir())
        return false;

    const json::Value *rejected = tamemount->get("auto_reject_items");
    if (rejected != nullptr && rejected->isArray()) {
        for (const std::unique_ptr<json::Value> &entry: rejected->mArray) {
            const json::Value *item = entry->isObject() ? entry->get("item") : entry.get();
            if (item == nullptr || !BehaviorItems(item).contains(held))
                continue;

            owner.playLevelSound(owner.getLevelFor(*this), MAD_SOUND, getPosition(), getIdentifier());
            return true;
        }
    }

    const json::Value *feedItems = tamemount->get("feed_items");
    if (feedItems == nullptr || !feedItems->isArray())
        return false;

    for (const std::unique_ptr<json::Value> &entry: feedItems->mArray) {
        const json::Value *item = entry->isObject() ? entry->get("item") : entry.get();
        if (item == nullptr || !BehaviorItems(item).contains(held))
            continue;

        const int32_t maximum = (int32_t) numberIn(tamemount, "max_temper", 100.0f);
        int32_t &temper = _temper(*tamemount);
        temper = std::min(maximum, temper + (int32_t) numberIn(entry.get(), "temper_mod", 0.0f));
        used = true;
        owner.playLevelSound(owner.getLevelFor(*this), "eat", getPosition(), getIdentifier());
        return true;
    }
    return false;
}

bool MobActor::acceptsRider(const MobActor &rider, bool checkFamilies) const {
    const json::Value *rideable = getComponent(RIDEABLE_COMPONENT);
    if (rideable == nullptr || !isAlive() || isRiding())
        return false;

    const json::Value *seats = rideable->get("seat_count");
    const size_t seatCount = (size_t) std::max(1, seats == nullptr ? 1 : seats->integer(1));
    if (getPassengers().size() >= seatCount)
        return false;

    const json::Value *families = rideable->get("family_types");
    if (!checkFamilies || families == nullptr || !families->isArray())
        return true;

    for (const std::string &family: rider.getFamilies()) {
        for (const std::unique_ptr<json::Value> &allowed: families->mArray) {
            if (allowed->string() == family)
                return true;
        }
    }
    return false;
}

bool MobActor::_tryMount(ServerNetworkHandler &owner, ServerPlayer &player) {
    const json::Value *rideable = getComponent(RIDEABLE_COMPONENT);
    if (rideable == nullptr || player.isRiding() || !isAlive())
        return false;

    const json::Value *skip = rideable->get("crouching_skip_interact");
    if ((skip == nullptr || skip->boolean(true)) && player.getFlags().get(ActorFlag::Sneaking))
        return false;

    const json::Value *families = rideable->get("family_types");
    bool accepted = families == nullptr;
    if (families != nullptr && families->isArray()) {
        for (const std::unique_ptr<json::Value> &family: families->mArray) {
            if (family->string() == PLAYER_FAMILY)
                accepted = true;
        }
    }
    if (!accepted)
        return false;

    const size_t seats = (size_t) std::max(1, (int32_t) numberIn(rideable, "seat_count", 1.0f));
    if (getPassengers().size() >= seats)
        return false;

    return RideSystem::mount(owner, player, *this, true);
}

const EntityDefinitions::Rideable *MobActor::_rideable() const {
    const auto *fields = _fields<std::shared_ptr<const EntityDefinitions::Rideable>>(ComponentId::Rideable);
    return fields == nullptr ? nullptr : fields->get();
}

const EntityDefinitions::Rideable::Seat *MobActor::getSeat(size_t index, size_t passengerCount) const {
    const auto *rideable = _rideable();
    return rideable == nullptr ? nullptr : rideable->seatFor(index, passengerCount);
}

size_t MobActor::getSeatCount() const {
    const auto *rideable = _rideable();
    return rideable == nullptr ? 0 : rideable->mSeatCount;
}

void MobActor::_dropSeatlessRiders(ServerNetworkHandler &owner) {
    const size_t seats = getSeatCount();
    const bool lost = seats < mSeatCount;
    mSeatCount = seats;
    if (!lost || getPassengers().size() <= seats)
        return;

    const std::vector<int64_t> passengers = getPassengers();
    for (size_t index = seats; index < passengers.size(); ++index) {
        if (Actor *passenger = RideSystem::resolve(owner, passengers[index]))
            RideSystem::dismount(owner, *passenger, false);
    }
}

Vector3f MobActor::getSeatOffset(size_t index, size_t passengerCount) const {
    const auto *seat = getSeat(index, passengerCount);
    if (seat == nullptr || !seat->mPosition)
        return ServerActor::getSeatOffset(index, passengerCount);

    const Vector3f &position = *seat->mPosition;
    const float scale = mBoxData->mScale;
    return Vector3f(position.x * scale, position.y * scale, position.z * scale);
}

Vector3f MobActor::getDismountPosition(size_t index, size_t passengerCount) const {
    const auto *rideable = _rideable();
    if (rideable == nullptr || !rideable->mDismountOnTop)
        return ServerActor::getDismountPosition(index, passengerCount);

    const Vector3f position = getPosition();
    return Vector3f(position.x, position.y + getSize().mHeight, position.z);
}

void MobActor::onPassengerAdded(ServerNetworkHandler &owner, Actor &passenger) {
    RideControlSystem::reset(*this);
    if (passenger.isPlayer())
        static_cast<ServerPlayer &>(passenger).getJumpRidingScale() = JumpRidingScaleComponent();
    getNavigation().stop(*this);

    const auto *rideable = _rideable();
    if (rideable != nullptr && rideable->mOnRiderEnter)
        fireEvent(owner, *rideable->mOnRiderEnter, &passenger);
}

void MobActor::onPassengerRemoved(ServerNetworkHandler &owner, Actor &passenger) {
    RideControlSystem::reset(*this);
    RideControlSystem::stopRearing(*this);

    const auto *rideable = _rideable();
    if (rideable != nullptr && rideable->mOnRiderExit)
        fireEvent(owner, *rideable->mOnRiderExit, &passenger);
}

bool MobActor::isMountTaming() const {
    return getComponent(TAMEMOUNT_COMPONENT) != nullptr && !isTamed();
}

int32_t &MobActor::_temper(const json::Value &tamemount) {
    int32_t &temper = mMountTamingComponent->mTemper;
    if (temper < 0)
        temper = randomRange((int32_t) numberIn(&tamemount, "min_temper", 0.0f),
                             (int32_t) numberIn(&tamemount, "max_temper", 100.0f) - 1);
    return temper;
}

// every three seconds under a player it either lets itself be tamed or throws its riders off, a little calmer
void MobActor::_tickMountTaming(ServerNetworkHandler &owner) {
    int32_t &ticks = mMountTamingComponent->mTicks;
    if (!hasPassengers()) {
        ticks = 0;
        return;
    }
    if (!isMountTaming())
        return;

    Actor *rider = RideSystem::resolve(owner, getPassengers().front());
    if (rider == nullptr || !rider->isPlayer() || ++ticks < TAMING_TICKS)
        return;

    ticks = 0;
    const json::Value *tamemount = getComponent(TAMEMOUNT_COMPONENT);
    int32_t &temper = _temper(*tamemount);
    if (randomRange((int32_t) numberIn(tamemount, "min_temper", 0.0f),
                    (int32_t) numberIn(tamemount, "max_temper", 100.0f) - 1) < temper) {
        tameTo(owner, *rider, TAMEMOUNT_COMPONENT, true);
        return;
    }

    temper += (int32_t) numberIn(tamemount, "attempt_temper_mod", (float) DEFAULT_TEMPER_ATTEMPT_MOD);
    RideSystem::ejectAll(owner, *this);
    // a llama is as angry, but stays on its feet
    if (_component(ComponentId::JumpStrength) != nullptr)
        RideControlSystem::rear(*this);
    owner.broadcastActorEvent(*this, EntityEventType::TamingFailed);
    owner.playLevelSound(owner.getLevelFor(*this), MAD_SOUND, getPosition(), getIdentifier());
}

bool MobActor::_tryInteract(ServerNetworkHandler &owner, ServerPlayer &player) {
    const json::Value *interact = getComponent("minecraft:interact");
    if (interact == nullptr)
        return false;

    const json::Value *list = interact->get("interactions");
    std::vector<const json::Value *> interactions;
    if (list != nullptr && list->isArray()) {
        for (const std::unique_ptr<json::Value> &entry: list->mArray)
            interactions.push_back(entry.get());
    } else {
        interactions.push_back(list != nullptr ? list : interact);
    }

    const ItemStack clicked = player.getInventory().getItemInHand();
    for (const json::Value *interaction: interactions) {
        const int32_t cooldown = (int32_t) (numberIn(interaction, "cooldown", 0.0f) * TICKS_PER_SECOND);
        if (cooldown > 0 && mInteract->mCooldownCounter > 0)
            continue;

        const json::Value *onInteract = interaction->get("on_interact");
        const json::Value *filters = onInteract == nullptr ? nullptr : onInteract->get("filters");
        if (filters != nullptr && !EntityFilter::test(*filters, owner, *this, &player))
            continue;

        const int64_t hurtCooldown = (int64_t) (numberIn(interaction, "cooldown_after_being_attacked", 0.0f)
                                                * TICKS_PER_SECOND);
        if (hurtCooldown > 0 && owner.getCurrentTick() - mLastHurtTick < hurtCooldown)
            continue;

        const json::Value *admire = interaction->get("admire");
        const bool admires = admire != nullptr && admire->boolean(false);
        if (admires && !getAdmiration().canAdmire(owner, *this))
            continue;

        const bool takesItem = flagIn(*interaction, "take_item");
        const bool givesItem = flagIn(*interaction, "give_item");
        if (takesItem || givesItem) {
            ItemStack held = player.getInventory().getItemInHand();
            ItemStack carried = getEquipment().getSlot(MobEquipment::MAINHAND);
            if (takesItem && carried.isAir() && !held.isAir()) {
                held.mCount = 1;
                getEquipment().setSlot(MobEquipment::MAINHAND, std::move(held));
                mOwnerId = player.getUniqueId();
                mLegacyOwnerName.clear();
                setPersistent(true);
                player.consumeOneHeldItem();
            } else if (givesItem && !carried.isAir() && held.isAir()) {
                getEquipment().setSlot(MobEquipment::MAINHAND, ItemStack::air());
                mOwnerId = NO_OWNER;
                mLegacyOwnerName.clear();
                _givePlayerItem(owner, player, std::move(carried));
                getEquipment().dropInventory(owner, owner.getLevelFor(*this), getPosition());
            } else {
                continue;
            }
            getEquipment().broadcast(owner, *this);
            _syncOwner(owner);
        }

        const json::Value *equipSlot = interaction->get("equip_item_slot");
        const json::Value *dropSlot = interaction->get("drop_item_slot");
        // dropping into the slot being filled is a swap: the old item leaves first
        const bool swaps = equipSlot != nullptr && dropSlot != nullptr && dropSlot->string() == equipSlot->string()
                           && MobEquipment::slotIndexOf(equipSlot->string()) >= 0
                           && !player.getInventory().getItemInHand().isAir();
        if (swaps)
            _dropEquipmentSlot(owner, dropSlot->string(), numberIn(interaction, "drop_item_y_offset", 0.0f));
        if (equipSlot != nullptr && !_equipFromHand(owner, player, equipSlot->string()))
            continue;

        if (admires) {
            const json::Value *barter = interaction->get("barter");
            getAdmiration().start(owner, *this, player.getInventory().getItemInHand(),
                              barter != nullptr && barter->boolean(false));
        }

        Level &level = owner.getLevelFor(*this);
        const json::Value *spawnItems = interaction->get("spawn_items");
        const json::Value *table = spawnItems == nullptr ? nullptr : spawnItems->get("table");
        if (table != nullptr)
            _spawnLoot(owner, level, table->string(), numberIn(spawnItems, "y_offset", 0.0f));

        if (dropSlot != nullptr && !swaps)
            _dropEquipmentSlot(owner, dropSlot->string(), numberIn(interaction, "drop_item_y_offset", 0.0f));

        const int32_t hurtItem = (int32_t) numberIn(interaction, "hurt_item", 0.0f);
        if (hurtItem > 0)
            owner.damagePlayerHeldItem(player, hurtItem);

        const json::Value *repair = interaction->get("repair_entity_item");
        const json::Value *repairSlot = repair == nullptr ? nullptr : repair->get("slot");
        if (repairSlot != nullptr
            && getEquipment().repairSlot(MobEquipment::slotIndexOf(repairSlot->string()),
                                     (int32_t) numberIn(repair, "amount", 0.0f)))
            getEquipment().broadcast(owner, *this);

        const json::Value *useItem = interaction->get("use_item");
        if (!takesItem && !givesItem && equipSlot == nullptr && useItem != nullptr && useItem->boolean(false))
            player.consumeOneHeldItem();

        const float healthAmount = numberIn(interaction, "health_amount", 0.0f);
        if (healthAmount > 0.0f) {
            heal(healthAmount);
            owner.syncActorAttributes(*this);
        }

        const json::Value *transform = interaction->get("transform_to_item");
        if (transform != nullptr && transform->isString()) {
            LootDrop drop;
            LegacyItemMapper::splitData(transform->mString, drop.mIdentifier, drop.mData);
            const ItemStack converted = LootItems::toItemStack(owner, drop);
            // the last bucket becomes the milk even in creative, where it was not used up
            if (!converted.isAir() && clicked.mCount <= 1) {
                PlayerInventory &inventory = player.getInventory();
                inventory.setItemInHand(converted);
                player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory,
                                                      inventory.getSelectedSlot());
            } else if (!converted.isAir()) {
                _givePlayerItem(owner, player, converted);
            }
        }

        const json::Value *addItems = interaction->get("add_items");
        const json::Value *addTable = addItems == nullptr ? nullptr : addItems->get("table");
        if (addTable != nullptr) {
            for (ItemStack &stack: rollLoot(owner, addTable->string()))
                _givePlayerItem(owner, player, std::move(stack));
        }

        const json::Value *spawned = interaction->get("spawn_entities");
        if (spawned != nullptr && spawned->isArray()) {
            for (const std::unique_ptr<json::Value> &entity: spawned->mArray)
                owner.spawnActor(level, entity->string(), getPosition());
        } else if (spawned != nullptr && spawned->isString()) {
            owner.spawnActor(level, spawned->mString, getPosition());
        }

        const json::Value *particle = interaction->get("particle_on_start");
        if (particle != nullptr)
            _emitInteractParticle(owner, player, *particle, clicked);

        if (flagIn(*interaction, "swing"))
            _swingArm(owner, player);

        const json::Value *sound = interaction->get("play_sounds");
        if (sound != nullptr && sound->isString())
            owner.playLevelSound(level, sound->mString, getPosition(), getIdentifier());
        else if (sound != nullptr && sound->isArray()) {
            for (const std::unique_ptr<json::Value> &entry: sound->mArray)
                owner.playLevelSound(level, entry->string(), getPosition(), getIdentifier());
        }

        const json::Value *vibration = interaction->get("vibration");
        const GameEvent *gameEvent = vibration != nullptr && vibration->isString()
                                             ? GameEvents::fromName(vibration->mString)
                                             : nullptr;
        if (gameEvent != nullptr)
            level.postGameEvent(*gameEvent, getPosition(), &player);

        if (cooldown > 0)
            mInteract->mCooldownCounter = (int16_t) std::min(cooldown, (int32_t) INT16_MAX);

        EntityEvents::fireTrigger(owner, *this, onInteract, &player);
        return true;
    }
    return false;
}

const EntityDefinitions::Equippable::Slot *MobActor::_equippableSlot(int32_t index) const {
    const auto *equippable = _fields<EntityDefinitions::Equippable>(ComponentId::Equippable);
    if (equippable == nullptr || index < 0 || (size_t) index >= equippable->mSlots.size())
        return nullptr;
    return &equippable->mSlots[(size_t) index];
}

bool MobActor::_isBodySlot(int32_t index) const {
    const auto *slot = _equippableSlot(index);
    return slot != nullptr && slot->mBody;
}

bool MobActor::_equipFromHand(ServerNetworkHandler &owner, ServerPlayer &player, const std::string &slotName) {
    ItemStack held = player.getInventory().getItemInHand();
    if (held.isAir() || held.mCount <= 0)
        return false;

    held.mCount = 1;
    const int32_t equipmentSlot = MobEquipment::slotIndexOf(slotName);
    if (equipmentSlot >= 0) {
        if (!getEquipment().getSlot(equipmentSlot).isAir())
            return false;

        getEquipment().setSlot(equipmentSlot, std::move(held));
        player.consumeOneHeldItem();
        getEquipment().broadcast(owner, *this);
        return true;
    }

    const int32_t inventorySlot = (int32_t) std::strtol(slotName.c_str(), nullptr, 10);
    const auto *slot = _equippableSlot(inventorySlot);
    if (slot == nullptr || !_equippableItem(inventorySlot).isAir())
        return false;

    if (slot->mAccepted && !slot->mAccepted->contains(held))
        return false;

    _setEquippableItem(inventorySlot, std::move(held));
    player.consumeOneHeldItem();
    getEquipment().broadcast(owner, *this);
    EntityEvents::fireTrigger(owner, *this, slot->mOnEquip, &player);
    return true;
}

const ItemStack &MobActor::_equippableItem(int32_t index) const {
    if (_isBodySlot(index))
        return getEquipment().getSlot(MobEquipment::BODY);
    return getEquipment().getInventoryItem(index);
}

void MobActor::_setEquippableItem(int32_t index, ItemStack item) {
    if (_isBodySlot(index))
        getEquipment().setSlot(MobEquipment::BODY, std::move(item));
    else
        getEquipment().setInventoryItem(index, std::move(item));
}

bool MobActor::_acceptsInEquippableSlot(int32_t index, const ItemStack &item) const {
    const auto *slot = _equippableSlot(index);
    return slot == nullptr || !slot->mAccepted || slot->mAccepted->contains(item);
}

void MobActor::_dropEquipmentSlot(ServerNetworkHandler &owner, const std::string &slotName, float yOffset) {
    Level &level = owner.getLevelFor(*this);
    const Vector3f position = getPosition();
    const Vector3f dropPosition(position.x, position.y + yOffset, position.z);

    const int32_t equipmentSlot = MobEquipment::slotIndexOf(slotName);
    if (equipmentSlot >= 0) {
        if (getEquipment().dropSlot(owner, level, dropPosition, slotName))
            getEquipment().broadcast(owner, *this);
        return;
    }

    const int32_t inventorySlot = (int32_t) std::strtol(slotName.c_str(), nullptr, 10);
    ItemStack item = _equippableItem(inventorySlot);
    if (item.isAir())
        return;

    _setEquippableItem(inventorySlot, ItemStack::air());
    getEquipment().broadcast(owner, *this);
    owner.dropItem(level, dropPosition, item, ItemActorHandler::randomDropMotion(),
                   ItemActorHandler::DROP_PICKUP_DELAY);

    if (const auto *slot = _equippableSlot(inventorySlot))
        EntityEvents::fireTrigger(owner, *this, slot->mOnUnequip);
}

void MobActor::_emitInteractParticle(ServerNetworkHandler &owner, const ServerPlayer &player,
                                     const json::Value &particle, const ItemStack &held) {
    const json::Value *type = particle.get("particle_type");
    if (type != nullptr && type->string() == FOOD_PARTICLE) {
        owner.broadcastActorEvent(*this, EntityEventType::EatingItem, itemEventData(held));
        return;
    }

    int32_t shown = 0;
    for (const InteractParticle &entry: INTERACT_PARTICLES) {
        if (type != nullptr && type->string() == entry.mType)
            shown = entry.mParticle;
    }
    const json::Value *copper = particle.get("copper_event");
    int32_t copperEvent = 0;
    for (const CopperInteractEvent &entry: COPPER_INTERACT_EVENTS) {
        if (copper != nullptr && copper->string() == entry.mName)
            copperEvent = entry.mLevelEvent;
    }
    if (shown == 0 && copperEvent == 0)
        return;

    Vector3f position = getPosition();
    position.y += getSize().mHeight * 0.5f + numberIn(&particle, "particle_y_offset", 0.0f);

    // one block towards the player's eyes
    const json::Value *towards = particle.get("particle_offset_towards_interactor");
    if (towards != nullptr && towards->boolean(false)) {
        const Vector3f eyes = player.getEyePosition();
        const float dx = eyes.x - position.x;
        const float dy = eyes.y - position.y;
        const float dz = eyes.z - position.z;
        const float length = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (length >= 0.0001f) {
            position.x += dx / length;
            position.y += dy / length;
            position.z += dz / length;
        }
    }

    Level &level = owner.getLevelFor(*this);
    // the copper event goes out before the particle, as the game sends them
    if (copperEvent != 0)
        owner.broadcastLevelEvent(level, copperEvent, position, 0);
    if (shown != 0)
        owner.broadcastLevelEvent(level, PARTICLE_EVENT, position, shown);
}

void MobActor::_givePlayerItem(ServerNetworkHandler &owner, ServerPlayer &player, ItemStack item) {
    PlayerInventory &inventory = player.getInventory();
    if (inventory.getItemInHand().isAir()) {
        inventory.setItemInHand(std::move(item));
        player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, inventory.getSelectedSlot());
        return;
    }

    std::vector<int> touched;
    if (inventory.addItem(item, touched)) {
        for (int slot: touched)
            player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, slot);
        return;
    }

    owner.dropItem(owner.getLevelFor(player), player.getPosition(), item, ItemActorHandler::randomDropMotion(),
                   ItemActorHandler::DROP_PICKUP_DELAY);
}

void MobActor::_swingArm(ServerNetworkHandler &owner, const ServerPlayer &player) {
    AnimatePacket swing;
    swing.mAction = AnimatePacket::Action::SwingArm;
    swing.mRuntimeActorId = player.getRuntimeId();
    swing.mData = 0.0f;
    owner.sendToActorViewers(player, swing, true);
}

// an empty bucket catches a fish as well as one full of water
bool MobActor::_tryBucket(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held) {
    const BucketItem::Content content = BucketItem::getContent(held);
    if ((content != BucketItem::Content::Empty && content != BucketItem::Content::Water) || MobBucket::holdsMob(held)
        || !isAlive())
        return false;

    const ItemStack bucket = MobBucket::fill(owner, *this);
    if (bucket.isAir())
        return false;

    PlayerInventory &inventory = player.getInventory();
    if (held.mCount <= 1) {
        inventory.setItemInHand(bucket);
    } else {
        ItemStack rest = held;
        --rest.mCount;
        inventory.setItemInHand(std::move(rest));
        _givePlayerItem(owner, player, bucket);
    }
    player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, inventory.getSelectedSlot());
    owner.playLevelSound(owner.getLevelFor(*this), MobBucket::FILL_SOUND, getPosition(), getIdentifier());
    PlayerAchievements::onMobBucketed(owner, player, *this);
    _swingArm(owner, player);
    despawn();
    return true;
}

void MobActor::_eatFromHand(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held,
                            const json::Value *items) {
    const json::Value *result = nullptr;
    if (items != nullptr && items->isArray()) {
        for (const std::unique_ptr<json::Value> &entry: items->mArray) {
            if (result == nullptr && entry->isObject() && BehaviorItems(entry.get()).contains(held))
                result = entry->get("result_item");
        }
    }

    player.consumeOneHeldItem();
    if (result != nullptr && result->isString() && !player.isCreative()) {
        LootDrop drop;
        LegacyItemMapper::splitData(result->mString, drop.mIdentifier, drop.mData);
        const ItemStack left = LootItems::toItemStack(owner, drop);
        if (!left.isAir())
            _givePlayerItem(owner, player, left);
    }
    owner.broadcastActorEvent(*this, EntityEventType::EatingItem, itemEventData(held));
    owner.getLevelFor(*this).postGameEvent(GameEvents::ENTITY_INTERACT, getPosition(), &player);
}

bool MobActor::_tryTame(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held) {
    const json::Value *tameable = getComponent("minecraft:tameable");
    if (tameable == nullptr || isTamed() || !BehaviorItems(tameable->get("tame_items")).contains(held))
        return false;

    _eatFromHand(owner, player, held, tameable->get("tame_items"));
    const float probability = numberIn(tameable, "probability", 1.0f);
    if (std::uniform_real_distribution<float>(0.0f, 1.0f)(lifecycleRandom()) >= probability) {
        owner.broadcastActorEvent(*this, EntityEventType::TamingFailed);
        return true;
    }

    tameTo(owner, player, "minecraft:tameable", true);
    return true;
}

bool MobActor::tameTo(ServerNetworkHandler &owner, Actor &tamer, const char *component, bool showEffects) {
    const json::Value *settings = getComponent(component);
    if (settings == nullptr || isTamed() || owner.getScriptEngine().beforeEntityTamed(*this, tamer))
        return false;
    EventSignal<ActorTameBeforeEvent> &tame = owner.getEventBus().before().mActorTame;
    if (tame.hasSubscribers()) {
        ActorTameBeforeEvent event(*this, tamer);
        tame.emit(event);
        if (event.isCancelled())
            return false;
    }

    mOwnerId = tamer.getUniqueId();
    mLegacyOwnerName.clear();
    setPersistent(true);
    _setFlag(owner, ActorFlag::Tamed, true);
    _syncOwner(owner);
    if (showEffects)
        owner.broadcastActorEvent(*this, EntityEventType::TamingSucceeded);

    EntityEvents::fireTrigger(owner, *this, settings->get("tame_event"), &tamer);
    owner.getScriptEngine().onEntityTamed(*this, tamer);
    return true;
}

bool MobActor::tameWithoutOwner(ServerNetworkHandler &owner, const char *component, bool showEffects) {
    const json::Value *settings = getComponent(component);
    if (settings == nullptr || isTamed())
        return false;

    mOwnerless = true;
    setPersistent(true);
    _setFlag(owner, ActorFlag::Tamed, true);
    if (showEffects)
        owner.broadcastActorEvent(*this, EntityEventType::TamingSucceeded);
    EntityEvents::fireTrigger(owner, *this, settings->get("tame_event"), nullptr);
    return true;
}

bool MobActor::_tryFeedBaby(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held) {
    const auto *component = _component(ComponentId::Ageable);
    const auto *fields = _fields<EntityDefinitions::Ageable>(ComponentId::Ageable);
    // an angry mob takes nothing
    if (held.isAir() || fields == nullptr || fields->mDurationTicks < 0.0f || mAgeableComponent->mGrown
        || getFlags().get(ActorFlag::Angry))
        return false;

    const json::Value &ageable = *component->mJson;
    const json::Value *filters = ageable.get("interact_filters");
    if (filters != nullptr && !EntityFilter::test(*filters, owner, *this, &player))
        return false;

    const bool paused = mAgeableComponent->mPaused;
    if (BehaviorItems(ageable.get(paused ? "reset_growth_items" : "pause_growth_items")).contains(held)) {
        _eatFromHand(owner, player, held, nullptr);
        _setGrowthPaused(owner, !paused, ageable);
        return true;
    }

    if (fields->mFeedItems == nullptr || !fields->mFeedItems->contains(held))
        return false;

    float growth = DEFAULT_FEED_GROWTH;
    const json::Value *items = ageable.get("feed_items");
    if (items != nullptr && items->isArray()) {
        for (const std::unique_ptr<json::Value> &entry: items->mArray) {
            if (entry->isObject() && BehaviorItems(entry.get()).contains(held)) {
                growth = numberIn(entry.get(), "growth", DEFAULT_FEED_GROWTH);
                break;
            }
        }
    }
    const int32_t duration = (int32_t) fields->mDurationTicks;
    int32_t &age = mAgeableComponent->mAgeTicks;
    age = std::min(duration, age + (int32_t) ((float) duration * growth));
    _eatFromHand(owner, player, held, items);
    if (!mAgeableComponent->mPaused)
        owner.broadcastActorEvent(*this, EntityEventType::BabyAge);
    return true;
}

// either way the growth starts over
void MobActor::_setGrowthPaused(ServerNetworkHandler &owner, bool paused, const json::Value &ageable) {
    mAgeableComponent->mPaused = paused;
    mAgeableComponent->mAgeTicks = 0;

    Level &level = owner.getLevelFor(*this);
    Vector3f center = getPosition();
    center.y += getSize().mHeight * 0.5f;
    owner.broadcastLevelEvent(level, PARTICLE_EVENT, center, paused ? PAUSE_GROWTH_PARTICLE : RESET_GROWTH_PARTICLE);
    owner.playLevelSound(level, paused ? "pause_growth" : "reset_growth", getPosition(), getIdentifier());
    EntityEvents::fireTrigger(owner, *this, ageable.get(paused ? "on_pause_growth" : "on_reset_growth"));
}

bool MobActor::_tryStartLove(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held) {
    const auto *breedable = getBreedable();
    if (breedable == nullptr || _component(ComponentId::IsBaby) != nullptr || isInLove()
        || getFlags().get(ActorFlag::Pregnant) || getComponent("minecraft:is_pregnant") != nullptr
        || mBreedableComponent->mBreedCooldown > 0
        || !breedable->mBreedItems.contains(held))
        return false;

    if ((breedable->mRequireTame && !isTamed()) || (breedable->mRequireFullHealth && getHealth() < getMaxHealth())
        || (breedable->mLoveFilter != nullptr && !EntityFilter::test(*breedable->mLoveFilter, owner, *this, &player)))
        return false;

    _eatFromHand(owner, player, held, _component(ComponentId::Breedable)->mJson->get("breed_items"));
    mBreedableComponent->mLoveTicks = LOVE_TICKS;
    mBreedableComponent->mLoveCause = player.getUniqueId();
    _setFlag(owner, ActorFlag::InLove, true);
    owner.broadcastActorEvent(*this, EntityEventType::InLoveHearts);
    return true;
}

bool MobActor::_tryBribe(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held) {
    const json::Value *bribeable = getComponent("minecraft:bribeable");
    if (bribeable == nullptr || _entity().all_of<BribeableComponent>()
        || !BehaviorItems(bribeable->get("bribe_items")).contains(held))
        return false;

    _eatFromHand(owner, player, held, nullptr);
    if (!getFlags().get(ActorFlag::Bribed)) {
        _entity().emplace<BribeableComponent>().mBribeTicks = BRIBE_TICKS;
        mTickSystemsDirty = true;
        _setFlag(owner, ActorFlag::Bribed, true);
        PlayerAchievements::award(owner, player, AchievementId::Echolocation);
    }
    return true;
}

bool MobActor::_tryTrust(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held) {
    const json::Value *trusting = getComponent("minecraft:trusting");
    if (trusting == nullptr || getFlags().get(ActorFlag::Trusting)
        || !BehaviorItems(trusting->get("trust_items")).contains(held))
        return false;

    _eatFromHand(owner, player, held, nullptr);
    if (std::uniform_real_distribution<float>(0.0f, 1.0f)(lifecycleRandom())
        >= numberIn(trusting, "probability", 1.0f)) {
        owner.broadcastActorEvent(*this, EntityEventType::TamingFailed);
        return true;
    }

    setPersistent(true);
    _setFlag(owner, ActorFlag::Trusting, true);
    owner.broadcastActorEvent(*this, EntityEventType::TamingSucceeded);
    EntityEvents::fireTrigger(owner, *this, trusting->get("trust_event"), &player);
    return true;
}

// minecraft:giveable: the panda takes bamboo it has no use for as food, and snacks on it
bool MobActor::_tryGive(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held) {
    const json::Value *giveable = getComponent("minecraft:giveable");
    const json::Value *triggers = giveable == nullptr ? nullptr : giveable->get("triggers");
    if (triggers == nullptr || held.isAir() || !getEquipment().getSlot(MobEquipment::MAINHAND).isAir())
        return false;

    const int64_t now = owner.getCurrentTick();
    auto &nextGives = _entity().get_or_emplace<GiveableComponent>().mNextGives;
    const size_t count = triggers->isArray() ? triggers->mArray.size() : 1;
    nextGives.resize(count, 0);
    for (size_t index = 0; index < count; ++index) {
        const json::Value &trigger = triggers->isArray() ? *triggers->mArray[index] : *triggers;
        if (now < nextGives[index] || !BehaviorItems(trigger.get("items")).contains(held))
            continue;

        nextGives[index] = now + (int64_t) (numberIn(&trigger, "cooldown", 0.0f) * (float) TICKS_PER_SECOND);
        ItemStack given = held;
        given.mCount = 1;
        getEquipment().setSlot(MobEquipment::MAINHAND, std::move(given));
        getEquipment().broadcast(owner, *this);
        player.consumeOneHeldItem();
        EntityEvents::fireTrigger(owner, *this, trigger.get("on_give"), &player);
        return true;
    }
    return false;
}

bool MobActor::_trySit(ServerNetworkHandler &owner, ServerPlayer &player) {
    if (getComponent("minecraft:sittable") == nullptr || !isOwnedBy(player))
        return false;

    const bool sits = !isSitting();
    setSitting(owner, sits);
    EntityEvents::fireTrigger(owner, *this,
                              getComponent("minecraft:sittable")->get(sits ? "sit_event" : "stand_event"), &player);
    owner.getLevelFor(*this).postGameEvent(GameEvents::ENTITY_INTERACT, getPosition(), &player);
    return true;
}

void MobActor::setSitting(ServerNetworkHandler &owner, bool sitting) {
    mSitComponent->mSitting = sitting;
    _setFlag(owner, ActorFlag::Sitting, sitting);
}

bool MobActor::_tryDye(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held) {
    if (held.isAir() || getComponent(IS_DYEABLE_COMPONENT) == nullptr)
        return false;

    const uint8_t color = DyeColor::fromIdentifier(std::string(held.mDefinition->getIdentifier()), DYE_SUFFIX);
    if (color == DyeColor::INVALID || (hasColor() && getColor() == (int32_t) color))
        return false;

    setColor(owner, (int32_t) color);
    player.consumeOneHeldItem();
    Level &level = owner.getLevelFor(*this);
    level.postGameEvent(GameEvents::ENTITY_INTERACT, getPosition(), &player);
    owner.broadcastLevelEvent(level, DYE_EVENT, getPosition(), 0);
    return true;
}

bool MobActor::_tryHeal(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held, bool &used) {
    const json::Value *healable = getComponent(HEALABLE_COMPONENT);
    if (healable == nullptr || held.isAir())
        return false;

    const json::Value *forceUse = healable->get("force_use");
    if (getHealth() >= getMaxHealth() && (forceUse == nullptr || !forceUse->boolean(false)))
        return false;

    const json::Value *filters = healable->get("filters");
    if (filters != nullptr && !EntityFilter::test(*filters, owner, *this, &player))
        return false;

    const json::Value *items = healable->get("items");
    if (items == nullptr || !items->isArray())
        return false;

    for (const std::unique_ptr<json::Value> &item: items->mArray) {
        if (!BehaviorItems(item.get()).contains(held))
            continue;

        heal(numberIn(item.get(), "heal_amount", 0.0f));
        const json::Value *effects = item->get("effects");
        if (effects != nullptr && effects->isArray()) {
            for (const std::unique_ptr<json::Value> &entry: effects->mArray) {
                const json::Value *name = entry->get("name");
                MobEffectId id;
                if (name == nullptr || !parseMobEffect(name->string(), id))
                    continue;
                const float chance = numberIn(entry.get(), "chance", 1.0f);
                if (chance < 1.0f && std::uniform_real_distribution<float>(0.0f, 1.0f)(lifecycleRandom()) >= chance)
                    continue;
                // healable effect durations are in seconds
                owner.addEffect(*this, id, (int32_t) numberIn(entry.get(), "amplifier", 0.0f),
                                secondsToTicks(numberIn(entry.get(), "duration", 0.0f)));
            }
        }

        // the nautilus' buckets and the like give an emptied one back
        const json::Value *result = item->get("result_item");
        if (result != nullptr && BucketItem::applyResult(owner, player, held, result->string().c_str())) {
            owner.syncActorAttributes(*this);
            return true;
        }

        used = true;
        owner.syncActorAttributes(*this);
        return true;
    }
    return false;
}

bool MobActor::hasColor() const {
    return getComponent(COLOR_COMPONENT) != nullptr || getComponent(IS_DYEABLE_COMPONENT) != nullptr;
}

int32_t MobActor::getColor() const {
    return mColor.has_value() ? *mColor : (int32_t) numberIn(getComponent(COLOR_COMPONENT), "value", 0.0f);
}

void MobActor::setColor(ServerNetworkHandler &owner, int32_t color) {
    mColor = color;

    EntityDataMap metadata;
    EntityDataEntry entry;
    entry.mId = ActorFlags::COLOR_DATA_ID;
    entry.mFormat = EntityDataFormat::Byte;
    entry.mByteValue = (int8_t) color;
    metadata.mEntries.push_back(entry);
    owner.sendActorMetadata(*this, metadata);
}

void MobActor::inheritColor(ServerNetworkHandler &owner, const MobActor &firstParent, const MobActor &secondParent) {
    const json::Value *offspring = getComponent("minecraft:offspring");
    const json::Value *combine = offspring == nullptr ? nullptr : offspring->get("combine_parent_colors");
    if (combine == nullptr || !combine->boolean(false) || !firstParent.hasColor() || !secondParent.hasColor())
        return;

    const int32_t first = firstParent.getColor();
    const int32_t second = secondParent.getColor();
    setColor(owner, _mixColors(first, second));
}

int32_t MobActor::_mixColors(int32_t first, int32_t second) {
    const int32_t picked = std::uniform_int_distribution<int32_t>(0, 1)(lifecycleRandom()) == 0 ? first : second;
    if (first == second || first < 0 || first >= DyeColor::COUNT || second < 0 || second >= DyeColor::COUNT)
        return picked;

    // the two dyes' crafting recipe gives the mixed color, as on a crafting table
    const std::string firstDye = DyeColor::identifier((uint8_t) first, DYE_SUFFIX);
    const std::string secondDye = DyeColor::identifier((uint8_t) second, DYE_SUFFIX);
    const CraftingRecipeData *recipes = CraftingRecipeTable::getRecipes();
    const CraftingIngredientData *ingredients = CraftingRecipeTable::getIngredients();
    const CraftingOutputData *outputs = CraftingRecipeTable::getOutputs();
    for (size_t index = 0; index < CraftingRecipeTable::getRecipeCount(); ++index) {
        const CraftingRecipeData &recipe = recipes[index];
        if (recipe.mIngredientCount != 2 || recipe.mOutputCount != 1)
            continue;

        const char *a = ingredients[recipe.mIngredientOffset].mItemId;
        const char *b = ingredients[recipe.mIngredientOffset + 1].mItemId;
        if (a == nullptr || b == nullptr
            || !((firstDye == a && secondDye == b) || (firstDye == b && secondDye == a)))
            continue;

        const uint8_t mixed = DyeColor::fromIdentifier(outputs[recipe.mOutputOffset].mItemId, DYE_SUFFIX);
        if (mixed != DyeColor::INVALID)
            return (int32_t) mixed;
    }
    return picked;
}

void MobActor::inheritOwner(ServerNetworkHandler &owner, const MobActor &firstParent, const MobActor &secondParent) {
    const json::Value *offspring = getComponent("minecraft:offspring");
    const json::Value *inherit = offspring == nullptr ? nullptr : offspring->get("inherit_tamed");
    if (inherit != nullptr && !inherit->boolean(true))
        return;

    const MobActor &parent = firstParent.getOwnerId() != NO_OWNER ? firstParent : secondParent;
    if (parent.getOwnerId() == NO_OWNER || isTamed())
        return;

    mOwnerId = parent.getOwnerId();
    setPersistent(true);
    _setFlag(owner, ActorFlag::Tamed, true);
    _syncOwner(owner);
}
