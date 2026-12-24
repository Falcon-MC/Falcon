#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/Player/Achievement.h"
#include "World/Actor/Player/FogStack.h"
#include "World/Actor/Player/PlayerInventoryComponent.h"
#include "Network/ConnectionRequest.h"
#include "World/Actor/Movement/MovementConstants.h"

#include "World/Actor/DynamicPropertyStore.h"
#include "World/Actor/ActorClassRegistry.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/ServerActor.h"
#include "World/Actor/Projectile/ProjectileActor.h"
#include "World/Level/Block/Inventory/EnderChestInventoryStore.h"
#include "Core/Math/MathConstants.h"
#include "World/Inventory/ItemStackNbt.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Item/ItemData.h"
#include "World/Item/ItemDurability.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Item/VanillaItems.h"
#include "World/Level/Storage/FalconDataVersion.h"
#include "World/Level/Level.h"
#include "Network/Handler/InventoryHandler.h"
#include "Network/Handler/MovementHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/AnimatePacket.h"
#include "Protocol/Packets/CameraInstructionPacket.h"
#include "Protocol/Packets/SetHudPacket.h"
#include "Protocol/Packets/UpdateClientInputLocksPacket.h"
#include "Protocol/Packets/ActorEventPacket.h"
#include "Protocol/Packets/PlaySoundPacket.h"
#include "Protocol/Packets/PlayerStartItemCooldownPacket.h"
#include "Protocol/Packets/SetActorMotionPacket.h"
#include "Protocol/Packets/SetTitlePacket.h"
#include "Protocol/Packets/TextPacket.h"
#include "Protocol/Packets/MobEffectPacket.h"
#include "Protocol/Packets/MovePlayerPacket.h"
#include "Server/CameraPresetRegistry.h"
#include "Protocol/Types/StartGameTypes.h"
#include "Scripting/Binding/ScriptRaycast.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "Server/Localization.h"
#include "Server/Translatable.h"
#include "World/Item/ItemProperties.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <utility>

namespace {
    // the vanilla table already counts the empty hand's 1; minecraft:damage adds to it
    float weaponBaseDamage(const ItemStack &weapon, const ItemData *data) {
        if (data != nullptr && data->mAttackDamage > 0)
            return (float) data->mAttackDamage;
        const CustomItemDefinition *custom = weapon.isAir() || weapon.mDefinition == nullptr
                                                     ? nullptr
                                                     : CustomContentRegistry::getInstance().findItem(
                                                               weapon.mDefinition->getIdentifier());
        return custom == nullptr ? 1.0f : 1.0f + (float) custom->mDamage;
    }

    const char *TAG_POS = "Pos";
    const char *TAG_MOTION = "Motion";
    const char *TAG_ROTATION = "Rotation";
    const char *TAG_HEALTH = "Health";
    const char *TAG_FIRE = "Fire";
    const char *TAG_AIR = "Air";
    const char *TAG_GAME_MODE = "playerGameType";
    const char *TAG_TIME_SINCE_REST = "TimeSinceRest";
    const char *TAG_FIRST_PLAYED = "firstPlayed";
    const char *TAG_LAST_PLAYED = "lastPlayed";
    const char *TAG_LAST_KNOWN_XUID = "LastKnownXUID";
    const char *TAG_NAME = "NameTag";
    const char *TAG_INVENTORY = "Inventory";
    const char *TAG_OFF_INVENTORY = "OffInventory";
    const char *TAG_ENDER_ITEMS = "EnderItems";
    const char *TAG_SELECTED_SLOT = "SelectedInventorySlot";
    const char *TAG_FOOD_LEVEL = "foodLevel";
    const char *TAG_FOOD_EXHAUSTION_LEVEL = "foodExhaustionLevel";
    const char *TAG_FOOD_SATURATION_LEVEL = "foodSaturationLevel";
    const char *TAG_FOOD_TICK_TIMER = "foodTickTimer";
    const char *TAG_XP_LEVEL = "XpLevel";
    const char *TAG_XP_PROGRESS = "XpP";
    const char *TAG_LIFETIME_XP_TOTAL = "XpTotal";
    const char *TAG_ACTIVE_EFFECTS = "ActiveEffects";
    const char *TAG_SPAWN_X = "SpawnX";
    const char *TAG_SPAWN_Y = "SpawnY";
    const char *TAG_SPAWN_Z = "SpawnZ";
    const char *TAG_SPAWN_LEVEL = "SpawnLevel";
    const char *TAG_SPAWN_BLOCK_X = "SpawnBlockPositionX";
    const char *TAG_SPAWN_BLOCK_Y = "SpawnBlockPositionY";
    const char *TAG_SPAWN_BLOCK_Z = "SpawnBlockPositionZ";
    const char *TAG_SPAWN_DIMENSION = "SpawnDimension";
    const int32_t UNSET_SPAWN_DIMENSION = 3;
    const int32_t UNSET_SPAWN_COORDINATE = std::numeric_limits<int32_t>::min();

    int64_t currentTimeMillis() {
        using namespace std::chrono;
        return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
    }

    Tag floatList(float first, float second, float third) {
        return Tag::ofList(Tag::Type::Float, {Tag::ofFloat(first), Tag::ofFloat(second), Tag::ofFloat(third)});
    }

    float listValue(const Tag &data, const char *key, size_t index, float fallback) {
        const Tag *list = data.get(key);
        if (list == nullptr || list->getType() != Tag::Type::List)
            return fallback;

        const std::vector<Tag> &values = list->getList();
        if (index >= values.size())
            return fallback;

        return values[index].asFloat();
    }

    constexpr float MAX_REACH = 8.0f;
    constexpr float FACING_MIN_DISTANCE = 1.0e-4f;
    constexpr float SPIN_ATTACK_DAMAGE = 8.0f;
    constexpr float SPIN_ATTACK_REACH = 1.0f;
    constexpr int ATTACK_COOLDOWN_TICKS = 10;

    void broadcastEvent(ServerNetworkHandler &owner, const Actor &actor, EntityEventType eventType) {
        ActorEventPacket packet;
        packet.mRuntimeActorId = actor.getRuntimeId();
        packet.mEventId = (uint8_t) eventType;
        packet.mEventData = 0;
        packet.mHasFirePosition = false;

        owner.sendToActorViewers(actor, packet, true);
    }

    void broadcastAnimation(ServerNetworkHandler &owner, const Actor &actor, AnimatePacket::Action action) {
        AnimatePacket packet;
        packet.mAction = action;
        packet.mRuntimeActorId = actor.getRuntimeId();
        packet.mData = 0.0f;
        packet.mSwingSource.clear();

        owner.sendToActorViewers(actor, packet, true);
    }

    void sendMotion(ServerNetworkHandler &owner, const ServerPlayer &player) {
        SetActorMotionPacket packet;
        packet.mRuntimeActorId = player.getRuntimeId();
        packet.mMotion = player.getMotion();
        packet.mTick = (uint64_t) owner.getCurrentTick();

        owner.sendToActorViewers(player, packet, true);
    }

    void damageArmor(ServerNetworkHandler &owner, ServerPlayer &victim, float baseDamage) {
        const int durability = std::max(1, (int) std::floor(baseDamage / 4.0f));
        bool changed = false;
        PlayerInventory &inventory = victim.getInventory();
        for (int slot = 0; slot < PlayerInventory::ARMOR_SIZE; ++slot) {
            ItemStack armor = inventory.getArmor(slot);
            if (armor.isAir() || !ItemDurability::apply(&victim, armor, durability))
                continue;
            inventory.setArmor(slot, std::move(armor));
            changed = true;
        }

        if (changed) {
            victim.getInventoryManager().syncContents(InventoryManager::InventoryId::Armor);
            InventoryHandler::sendArmorContent(owner, victim);
        }
    }

    void damageHeldItem(ServerPlayer &attacker) {
        if (attacker.isCreative())
            return;

        PlayerInventory &inventory = attacker.getInventory();
        const int slot = inventory.getSelectedSlot();
        ItemStack held = inventory.getItemInHand();
        if (!ItemDurability::apply(&attacker, held, 1))
            return;

        inventory.setItem(slot, std::move(held));
        attacker.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, slot);
    }
}

bool ServerPlayer::canStandOnPowderSnow() const {
    const ItemStack &boots = getInventory().getArmor(PlayerInventory::ARMOR_FEET);
    return !boots.isAir() && boots.mDefinition->getIdentifier() == MovementPhysics::LEATHER_BOOTS;
}

float ServerPlayer::getBodyHeight() const {
    if (!hasScaleOverride())
        return MovementPhysics::PLAYER_HEIGHT;
    if (getFlags().get(ActorFlag::Swimming) || getFlags().get(ActorFlag::Gliding)
        || getFlags().get(ActorFlag::Crawling))
        return MovementPhysics::PLAYER_CRAWLING_HEIGHT * getScale();
    if (getFlags().get(ActorFlag::Sneaking))
        return MovementPhysics::PLAYER_SNEAKING_HEIGHT * getScale();
    return MovementPhysics::PLAYER_HEIGHT * getScale();
}

float ServerPlayer::getArmorKnockbackResistance() const {
    float resistance = 0.0f;
    for (int slot = 0; slot < PlayerInventory::ARMOR_SIZE; ++slot)
        resistance += ItemProperties::getArmorKnockbackResistance(getInventory().getArmor(slot));
    return resistance;
}

const std::vector<ActorPropertyDescription> *ServerPlayer::getPropertySchema() {
    static const std::string IDENTIFIER = "minecraft:player";
    const CustomActorDefinition *definition = CustomContentRegistry::getInstance().getActorDefinition(IDENTIFIER);
    if (definition != nullptr)
        return &definition->mProperties;
    return EntityDefinitions::findProperties(IDENTIFIER);
}

EntityProperties ServerPlayer::getNetworkProperties() const {
    const std::vector<ActorPropertyDescription> *schema = getPropertySchema();
    return schema == nullptr ? EntityProperties() : mPropertyValues.toNetwork(*schema);
}

void ServerPlayer::_copyComponentsTo(entt::handle destination) const {
    destination.emplace<PlayerInventoryComponent>(_entity().get<PlayerInventoryComponent>());
    destination.emplace<BreathableComponent>(*mBreathable);
}

void ServerPlayer::_bindComponents() noexcept {
    mBreathable = &_entity().get<BreathableComponent>();
}

ServerPlayer::ServerPlayer(const NetworkIdentifier &id, uint64_t runtimeId, PacketSender *sender)
        : Actor(runtimeId), mId(id), mLoginState(LoginState::Connecting),
          mInventory(*_entity().emplace<PlayerInventoryComponent>(std::make_shared<PlayerInventory>()).mInventory),
          mSender(sender) {
    _addKind<PlayerComponent>();
    mBreathable = &_entity().emplace<BreathableComponent>(MAX_AIR_SUPPLY);
    getEffects().setEventCallback([this](const MobEffectInstance &effect, MobEffectEvent event) {
        if (mSender == nullptr || !mEffectsNetworkReady)
            return;

        MobEffectPacket packet;
        packet.mRuntimeActorId = getRuntimeId();
        packet.mEvent = event == MobEffectEvent::Add      ? MobEffectPacket::Event::Add
                        : event == MobEffectEvent::Modify ? MobEffectPacket::Event::Modify
                                                          : MobEffectPacket::Event::Remove;
        packet.mEffectId = (int32_t) effect.mId;
        packet.mAmplifier = event == MobEffectEvent::Remove ? 0 : effect.mAmplifier;
        packet.mParticles = event == MobEffectEvent::Remove ? false : effect.mParticles;
        packet.mDuration = event == MobEffectEvent::Remove ? 0 : effect.mDuration;
        packet.mTick = 0;
        packet.mAmbient = event == MobEffectEvent::Remove ? false : effect.mAmbient;
        mSender->sendPacketTo(mId, packet);
        awaitMovementChange();
    });
}

std::string ServerPlayer::localize(const std::string &key, const std::vector<std::string> &parameters) const {
    return Localization::getInstance().translate(mLocale, key, parameters);
}

float ServerPlayer::_applyAttackerModifiers(float baseDamage, float damage) const {
    if (const MobEffectInstance *strength = getEffect(MobEffectId::Strength))
        damage += baseDamage * 0.3f * (float) strength->level();
    if (const MobEffectInstance *weakness = getEffect(MobEffectId::Weakness))
        damage -= baseDamage * 0.2f * (float) weakness->level();
    damage = std::max(0.0f, damage);

    if (_isCriticalHit())
        damage += damage * 0.5f;

    return damage;
}

bool ServerPlayer::_isCriticalHit() const {
    return !isFlying() && !isOnGround() && getFallDistance() > 0.0f && !hasEffect(MobEffectId::Blindness)
           && !getFlags().get(ActorFlag::Swimming) && !getFlags().get(ActorFlag::Riding)
           && !getFlags().get(ActorFlag::Gliding);
}

Vector3f ServerPlayer::getLookDirection() const {
    const float pitch = getRotation().x * MathConstants::DEGREES_TO_RADIANS_F;
    const float yaw = getRotation().y * MathConstants::DEGREES_TO_RADIANS_F;
    return Vector3f(-std::sin(yaw) * std::cos(pitch), -std::sin(pitch), std::cos(yaw) * std::cos(pitch));
}

bool ServerPlayer::_isFacing(ServerNetworkHandler &owner, const Vector3f &targetFeet, float width, float height) const {
    const float threshold = std::clamp(owner.getProperties().getPlayerMovementActionDirectionThreshold(), 0.0f, 1.0f);
    const Vector3f eye(getPosition().x, getPosition().y + getEyeHeight(), getPosition().z);
    const float half = width * 0.5f;
    const Vector3f look = getLookDirection();
    // the client only attacks what its look ray hits: from inside the box, the nearest point can be far off the look
    if (ScriptRaycast::intersectBox(eye, look, Vector3f(targetFeet.x - half, targetFeet.y, targetFeet.z - half),
                                    Vector3f(targetFeet.x + half, targetFeet.y + height, targetFeet.z + half))
        >= 0.0f)
        return true;

    const Vector3f closest(std::clamp(eye.x, targetFeet.x - half, targetFeet.x + half),
                           std::clamp(eye.y, targetFeet.y, targetFeet.y + height),
                           std::clamp(eye.z, targetFeet.z - half, targetFeet.z + half));
    const Vector3f toTarget(closest.x - eye.x, closest.y - eye.y, closest.z - eye.z);
    const float length = std::sqrt(toTarget.x * toTarget.x + toTarget.y * toTarget.y + toTarget.z * toTarget.z);
    if (length < FACING_MIN_DISTANCE)
        return true;

    return (look.x * toTarget.x + look.y * toTarget.y + look.z * toTarget.z) / length >= threshold;
}

bool ServerPlayer::_attackCancelled(ServerNetworkHandler &owner, Actor &target) {
    EventSignal<PlayerAttackEntityBeforeEvent> &attack = owner.getEventBus().before().mPlayerAttackEntity;
    if (!attack.hasSubscribers())
        return false;
    PlayerAttackEntityBeforeEvent event(*this, target, getInventory().getItemInHand());
    attack.emit(event);
    return event.isCancelled();
}

void ServerPlayer::_emitHitEntity(ServerNetworkHandler &owner, Actor &target) {
    EventSignal<PlayerHitEntityAfterEvent> &hit = owner.getEventBus().after().mPlayerHitEntity;
    if (!hit.hasSubscribers())
        return;
    PlayerHitEntityAfterEvent event(*this, target);
    hit.emit(event);
}

// a punched projectile: shulker bullets break, fireballs and wind charges fly back the way the player looks
bool ServerPlayer::_attackProjectile(ServerNetworkHandler &owner, ServerActor &target, bool checkReach) {
    auto *projectile = dynamic_cast<ProjectileActor *>(&target);
    if (projectile == nullptr)
        return false;
    const Vector3f delta(target.getPosition().x - getPosition().x, target.getPosition().y - getPosition().y,
                         target.getPosition().z - getPosition().z);
    if (checkReach && delta.x * delta.x + delta.y * delta.y + delta.z * delta.z > MAX_REACH * MAX_REACH)
        return false;
    const ActorSize size = target.getSize();
    if (checkReach && !_isFacing(owner, target.getPosition(), size.mWidth, size.mHeight))
        return false;
    if (_attackCancelled(owner, target))
        return false;
    return projectile->onMeleeHit(owner, *this);
}

bool ServerPlayer::attackActor(ServerNetworkHandler &owner, uint64_t targetRuntimeId, bool checkReach) {
    ActorEventPacket swing;
    swing.mRuntimeActorId = getRuntimeId();
    swing.mEventId = (uint8_t) EntityEventType::ArmSwing;
    swing.mEventData = 0;
    swing.mHasFirePosition = false;
    owner.sendToActorViewers(*this, swing, false);

    if (!isSpawned() || isDead() || isSpectator())
        return false;

    interruptShieldForAttack(owner);

    ServerPlayer *victim = nullptr;
    for (auto &entry: owner.getPlayers()) {
        // same world and dimension only: else a client could attack across dimensions and worlds, pvp-off ones included
        if (entry.second.getRuntimeId() == targetRuntimeId && entry.second.sharesLevelWith(*this)) {
            victim = &entry.second;
            break;
        }
    }

    if (victim == nullptr) {
        for (auto &entry: owner.getActorMap()) {
            ServerActor &target = *entry.second;
            if (target.getRuntimeId() != targetRuntimeId || !target.isAlive() || !target.sharesLevelWith(*this))
                continue;
            if (target.isProjectile())
                return _attackProjectile(owner, target, checkReach);

            const Vector3f actorDelta(target.getPosition().x - getPosition().x,
                                      target.getPosition().y - getPosition().y,
                                      target.getPosition().z - getPosition().z);
            if (checkReach
                && actorDelta.x * actorDelta.x + actorDelta.y * actorDelta.y + actorDelta.z * actorDelta.z
                           > MAX_REACH * MAX_REACH)
                return false;

            const ActorSize size = target.getSize();
            if (checkReach && !_isFacing(owner, target.getPosition(), size.mWidth, size.mHeight))
                return false;

            owner.getScriptEngine().onPlayerSwingStart(*this, "Attack");
            if (_attackCancelled(owner, target))
                return false;
            owner.getScriptEngine().onEntityHitEntity(*this, target);
            _emitHitEntity(owner, target);
            if (!target.isAlive())
                return false;

            const ItemStack &weapon = getInventory().getItemInHand();
            const ItemData *weaponData = weapon.isAir() || weapon.mDefinition == nullptr
                                                 ? nullptr
                                                 : ItemDataTable::find(weapon.mDefinition->getIdentifier());
            const Item *weaponType = weapon.isAir() || weapon.mDefinition == nullptr
                                             ? nullptr
                                             : VanillaItems::fromIdentifier(weapon.mDefinition->getIdentifier());
            const float baseDamage = weaponBaseDamage(weapon, weaponData);
            float attackDamage = baseDamage;
            if (weaponType != nullptr)
                attackDamage = std::max(0.0f, attackDamage + weaponType->getAttackDamageBonus(weapon, *this));

            attackDamage = _applyAttackerModifiers(baseDamage,
                                                   attackDamage + target.getMeleeEnchantmentBonus(weapon));

            const bool critical = _isCriticalHit();
            const bool magic = target.getMeleeEnchantmentBonus(weapon) > 0.0f;
            const float healthBefore = target.getHealth();
            const float armorEfficiency = weaponType == nullptr ? 1.0f : weaponType->getArmorEfficiency(weapon);
            owner.damageActor(
                    target, attackDamage,
                    ActorDamageSource::attack("death.attack.player", target.getName(), *this, getName(), getPosition())
                            .withArmorEfficiency(armorEfficiency));
            const bool hurt = target.getHealth() < healthBefore;
            if (hurt && critical)
                broadcastAnimation(owner, target, AnimatePacket::Action::CriticalHit);
            if (hurt && magic)
                broadcastAnimation(owner, target, AnimatePacket::Action::MagicCriticalHit);
            if (target.isAlive())
                target.onMeleeEnchantmentHit(weapon);
            if (weaponType != nullptr)
                weaponType->onPostAttack(owner, *this, target, attackDamage, weapon);

            const int32_t weaponWear = weaponType != nullptr && !weaponType->wearsOnAttack()                 ? 0
                                       : (weaponData != nullptr && weaponData->mToolType == ToolType::Sword) ? 1
                                                                                                             : 2;
            owner.damagePlayerHeldItem(*this, owner.getScriptEngine().onItemHitEntity(*this, target, hurt, weaponWear));
            return true;
        }
    }

    if (victim == nullptr || victim == this || !victim->isSpawned() || victim->isDead()
        || victim->isSpectator()
        || victim->isCreative())
        return false;

    // pvp is read from the victim's world: a victim in a pvp-disabled world must be protected
    if (!owner.getWorldFor(*victim).getOverworld().getGameRules().getBool("pvp"))
        return false;

    const Vector3f delta(victim->getPosition().x - getPosition().x, victim->getPosition().y - getPosition().y,
                         victim->getPosition().z - getPosition().z);
    if (checkReach && delta.x * delta.x + delta.y * delta.y + delta.z * delta.z > MAX_REACH * MAX_REACH)
        return false;

    if (checkReach && !_isFacing(owner, victim->getPosition(), victim->getBodyWidth(), victim->getBodyHeight()))
        return false;

    owner.getScriptEngine().onPlayerSwingStart(*this, "Attack");
    if (_attackCancelled(owner, *victim))
        return false;
    owner.getScriptEngine().onEntityHitEntity(*this, *victim);
    _emitHitEntity(owner, *victim);
    if (victim->isDead())
        return false;

    const ItemStack &held = getInventory().getItemInHand();
    const ItemData *data = held.isAir() || held.mDefinition == nullptr
                                   ? nullptr
                                   : ItemDataTable::find(held.mDefinition->getIdentifier());
    const Item *heldType = held.isAir() || held.mDefinition == nullptr
                                   ? nullptr
                                   : VanillaItems::fromIdentifier(held.mDefinition->getIdentifier());
    const float baseDamage = weaponBaseDamage(held, data);
    float damage = baseDamage;

    if (heldType != nullptr)
        damage = std::max(0.0f, damage + heldType->getAttackDamageBonus(held, *this));

    damage = _applyAttackerModifiers(baseDamage, damage + victim->getMeleeEnchantmentBonus(held));

    const bool axe = data != nullptr && data->mToolType == ToolType::Axe;
    const bool coldTarget = victim->getAttackTime() <= 0;
    const float effectiveDamage = victim->getNoDamageTicks() > 0 ? damage - victim->getLastDamageAmount() : damage;
    const float armorEfficiency = heldType == nullptr ? 1.0f : heldType->getArmorEfficiency(held);
    const ActorDamageSource source = ActorDamageSource::attack("death.attack.player", victim->getName(), *this,
                                                               getName(), getPosition())
                                             .disablingShield(axe)
                                             .withArmorEfficiency(armorEfficiency);

    const DamageResult result = owner.hurt(*victim, damage, source);
    if (result == DamageResult::Ignored)
        return false;

    const int32_t weaponWear = heldType != nullptr && !heldType->wearsOnAttack()         ? 0
                               : (data != nullptr && data->mToolType == ToolType::Sword) ? 1
                                                                                         : 2;
    if (result == DamageResult::Blocked) {
        owner.damagePlayerHeldItem(*this, owner.getScriptEngine().onItemHitEntity(*this, *victim, false, weaponWear));
        exhaust(0.1f);
        owner._sendAttributes(*this);
        return true;
    }

    if (heldType != nullptr)
        heldType->onPostAttack(owner, *this, *victim, effectiveDamage, held);

    owner.damagePlayerHeldItem(*this, owner.getScriptEngine().onItemHitEntity(*this, *victim, true, weaponWear));

    if (victim->isDead())
        return true;

    if (coldTarget)
        victim->setAttackTime(ATTACK_COOLDOWN_TICKS);

    if (coldTarget) {
        victim->knockBack(delta.x, delta.z, 0.4f);
        const int knockback = ItemEnchantments::getLevel(held, EnchantmentIds::KNOCKBACK);
        if (knockback > 0)
            victim->knockBack(delta.x, delta.z, 0.5f * (float) knockback);
        sendMotion(owner, *victim);
    }

    const int fireAspect = ItemEnchantments::getLevel(held, EnchantmentIds::FIRE_ASPECT);
    const bool wasOnFire = victim->isOnFire();
    if (fireAspect > 0 && !victim->hasEffect(MobEffectId::FireResistance))
        victim->setFireTicks(std::max(victim->getFireTicks(), fireAspect * 4 * 20));
    if (wasOnFire != victim->isOnFire())
        owner._sendEntityData(*victim);

    // a hit a worn item absorbed never reaches the armor: nothing wears and thorns stay still
    const bool reachedArmor = result != DamageResult::Absorbed;
    if (reachedArmor)
        damageArmor(owner, *victim, effectiveDamage);

    int thornsDamage = 0;
    for (int slot = 0; reachedArmor && slot < PlayerInventory::ARMOR_SIZE; ++slot) {
        ItemStack armor = victim->getInventory().getArmor(slot);
        const int thorns = ItemEnchantments::getLevel(armor, EnchantmentIds::THORNS);
        if (thorns <= 0)
            continue;

        int itemDamage = 1;
        if ((std::rand() % 100) < std::min(100, thorns * 15)) {
            itemDamage = 3;
            thornsDamage += thorns > 10 ? thorns - 10 : 1 + std::rand() % 4;
        }
        if (ItemDurability::apply(victim, armor, itemDamage))
            victim->getInventory().setArmor(slot, std::move(armor));
    }
    if (thornsDamage > 0) {
        ActorDamageSource thornsSource = ActorDamageSource::environment("death.attack.thorns", getName());
        thornsSource.mDeathMessageParameters.push_back(victim->getName());
        thornsSource.mAttacker = victim;
        owner.hurt(*this, (float) thornsDamage, thornsSource.withoutArmor().withoutCooldown());
    }
    victim->getInventoryManager().syncContents(InventoryManager::InventoryId::Armor);
    InventoryHandler::sendArmorContent(owner, *victim);

    damageHeldItem(*this);
    exhaust(0.1f);
    owner._sendAttributes(*this);

    if (_isCriticalHit())
        broadcastAnimation(owner, *victim, AnimatePacket::Action::CriticalHit);
    if (victim->getMeleeEnchantmentBonus(held) > 0.0f)
        broadcastAnimation(owner, *victim, AnimatePacket::Action::MagicCriticalHit);
    return true;
}

namespace {
    const char *const SHIELD = "minecraft:shield";
    const char *const SHIELD_COOLDOWN_CATEGORY = "shield";
    const int32_t SHIELD_TRANSITION_TICKS = 2;
    const int32_t SHIELD_ATTACK_REENABLE_TICKS = 6;
    const int32_t SHIELD_DISABLE_TICKS = 100;
    const float SHIELD_MIN_DURABILITY_DAMAGE = 3.0f;
    const float SHIELD_KNOCKBACK = 0.4f;

    bool isShield(const ItemStack &item) {
        return !item.isAir() && item.mDefinition != nullptr && item.mDefinition->getIdentifier() == SHIELD;
    }
}

bool ServerPlayer::_hasShieldReady(int64_t currentTick) const {
    if (currentTick < mShieldDisabledUntilTick)
        return false;

    return isShield(mInventory.getItemInHand()) || isShield(mInventory.getOffhand());
}

bool ServerPlayer::_shouldRaiseShield(int64_t currentTick) const {
    return isSpawned() && !isDead() && getFlags().get(ActorFlag::Sneaking) && mShieldInterruptTicks <= 0
           && !isSpectator() && _hasShieldReady(currentTick);
}

bool ServerPlayer::isBlockingWithShield() const {
    return getFlags().get(ActorFlag::Blocking);
}

void ServerPlayer::_setShieldFlags(ServerNetworkHandler &owner, bool blocking, bool transition) {
    if (getFlags().get(ActorFlag::Blocking) == blocking && getFlags().get(ActorFlag::TransitionBlocking) == transition)
        return;

    getFlags().set(ActorFlag::Blocking, blocking);
    getFlags().set(ActorFlag::TransitionBlocking, transition);
    owner._sendEntityData(*this);
}

void ServerPlayer::tickShield(ServerNetworkHandler &owner) {
    const int64_t currentTick = owner.getCurrentTick();

    if (mShieldTransitionTicks > 0) {
        --mShieldTransitionTicks;
        if (mShieldTransitionTicks == 0 && getFlags().get(ActorFlag::TransitionBlocking))
            _setShieldFlags(owner, getFlags().get(ActorFlag::Blocking), false);
    }

    if (mShieldInterruptTicks > 0) {
        --mShieldInterruptTicks;
        if (mShieldInterruptTicks > 0)
            return;

        if (!mShieldReblockAfterAttack)
            return;

        mShieldReblockAfterAttack = false;
    }

    const bool raise = _shouldRaiseShield(currentTick);
    if (raise == isBlockingWithShield())
        return;

    mShieldTransitionTicks = SHIELD_TRANSITION_TICKS;
    _setShieldFlags(owner, raise, true);
}

void ServerPlayer::interruptShieldForAttack(ServerNetworkHandler &owner) {
    if (mShieldInterruptTicks > 0 || !getFlags().get(ActorFlag::Sneaking) || !_hasShieldReady(owner.getCurrentTick()))
        return;

    mShieldReblockAfterAttack = true;
    mShieldInterruptTicks = SHIELD_ATTACK_REENABLE_TICKS;
    mShieldTransitionTicks = SHIELD_TRANSITION_TICKS;
    _setShieldFlags(owner, false, true);
}

void ServerPlayer::_damageShield(ServerNetworkHandler &owner, float damage) {
    if (damage < SHIELD_MIN_DURABILITY_DAMAGE || isCreative())
        return;

    const int amount = 1 + (int) std::floor(damage);
    if (isShield(mInventory.getItemInHand())) {
        const int slot = mInventory.getSelectedSlot();
        ItemStack shield = mInventory.getItemInHand();
        if (!ItemDurability::apply(this, shield, amount))
            return;

        mInventory.setItem(slot, std::move(shield));
        mInventoryManager.syncSlot(InventoryManager::InventoryId::Inventory, slot);
        return;
    }

    ItemStack shield = mInventory.getOffhand();
    if (!ItemDurability::apply(this, shield, amount))
        return;

    mInventory.setOffhand(std::move(shield));
    mInventoryManager.syncSlot(InventoryManager::InventoryId::Offhand, 0);
}

bool ServerPlayer::blockWithShield(ServerNetworkHandler &owner, const Vector3f &source, float damage, Actor *attacker,
                                   bool disablesShield) {
    if (!isBlockingWithShield() || !_hasShieldReady(owner.getCurrentTick()))
        return false;

    const Vector3f position = getPosition();
    const float yaw = getRotation().y * MathConstants::PI_F / 180.0f;
    const float towardX = source.x - position.x;
    const float towardZ = source.z - position.z;
    if (-std::sin(yaw) * towardX + std::cos(yaw) * towardZ <= 0.0f)
        return false;

    owner.playNamedSound(owner.getLevelFor(*this), PlaySoundName::SHIELD_BLOCK, position, 1.0f, 1.0f);
    _damageShield(owner, damage);

    if (attacker != nullptr) {
        const Vector3f attackerPosition = attacker->getPosition();
        owner.knockBack(*attacker, attackerPosition.x - position.x, attackerPosition.z - position.z, SHIELD_KNOCKBACK);
    }

    if (disablesShield) {
        mShieldDisabledUntilTick = owner.getCurrentTick() + SHIELD_DISABLE_TICKS;
        owner.startPlayerItemCooldown(*this, SHIELD_COOLDOWN_CATEGORY, SHIELD_DISABLE_TICKS);
        mShieldTransitionTicks = 0;
        _setShieldFlags(owner, false, false);
    }

    return true;
}

void ServerPlayer::startSpinAttack(ServerNetworkHandler &owner, int32_t ticks) {
    mSpinAttackTicks = ticks;
    getFlags().set(ActorFlag::SpinAttack, true);
    resetFallDistance();
    owner._sendEntityData(*this);
}

void ServerPlayer::tickSpinAttack(ServerNetworkHandler &owner) {
    if (mSpinAttackTicks <= 0)
        return;

    resetFallDistance();

    if (isDead()) {
        mSpinAttackTicks = 0;
        getFlags().set(ActorFlag::SpinAttack, false);
        owner._sendEntityData(*this);
        return;
    }

    const Vector3f position = getPosition();

    const auto reaches = [this, &position](const Vector3f &target, float width, float height) {
        const float halfWidth = (width + getBodyWidth()) * 0.5f + SPIN_ATTACK_REACH;
        if (std::fabs(target.x - position.x) > halfWidth || std::fabs(target.z - position.z) > halfWidth)
            return false;
        return target.y + height >= position.y && target.y <= position.y + getBodyHeight();
    };

    for (auto &entry: owner.getActorMap()) {
        ServerActor &target = *entry.second;
        if (!target.isAlive() || target.isDead() || target.isProjectile() || target.getNoDamageTicks() > 0
            || !target.sharesLevelWith(*this))
            continue;

        const ActorSize size = target.getSize();
        if (reaches(target.getPosition(), size.mWidth, size.mHeight))
            owner.damageActor(
                    target, SPIN_ATTACK_DAMAGE,
                    ActorDamageSource::attack("death.attack.player", target.getName(), *this, getName(), position)
                            .withoutArmor());
    }

    for (auto &entry: owner.getPlayers()) {
        ServerPlayer &target = entry.second;
        if (&target == this || !target.isSpawned() || target.isDead() || target.getNoDamageTicks() > 0)
            continue;
        if (target.isCreative()
            || target.isSpectator())
            continue;

        if (reaches(target.getPosition(), target.getBodyWidth(), target.getBodyHeight()))
            owner.hurt(target, SPIN_ATTACK_DAMAGE,
                       ActorDamageSource::attack("death.attack.player", target.getName(), *this, getName(), position)
                               .withoutArmor()
                               .withoutCooldown());
    }

    --mSpinAttackTicks;
    if (mSpinAttackTicks <= 0) {
        getFlags().set(ActorFlag::SpinAttack, false);
        owner._sendEntityData(*this);
    }
}

void ServerPlayer::teleport(ServerNetworkHandler &owner, const Vector3f &position, MovePlayerTeleportationCause cause) {
    Actor::teleport(position);
    // the destination decides the ground: a player grounded before is not assumed grounded after
    setOnGround(MovementHandler::checkLoadedGroundState(owner.getLevelFor(*this), position, this));
    markTeleported();
    clearPendingMove();

    MovePlayerPacket packet;
    packet.mRuntimeActorId = (int64_t) getRuntimeId();
    const float baseOffset = isSleeping() ? MovementPhysics::PLAYER_SLEEPING_BASE_OFFSET
                                          : MovementPhysics::PLAYER_BASE_OFFSET;
    packet.mPosition = Vector3f(getPosition().x, getPosition().y + baseOffset, getPosition().z);
    packet.mRotation = getRotation();
    packet.mMode = MovePlayerMode::Teleport;
    packet.mOnGround = isOnGround();
    packet.mTeleportationCause = cause;
    packet.mActorType = 0;
    const int64_t inputTick = mMovementInputs.lastProcessedTick();
    packet.mTick = inputTick < 0 ? 0 : (uint64_t) inputTick;
    owner.getNetworkHandler().send(getNetworkIdentifier(), packet, owner.getCodecContext());

    ChunkStreamHandler::handleTeleport(owner, *this);
}

void ServerPlayer::applyServerMotion(ServerNetworkHandler &owner, const Vector3f &motion) {
    setMotion(motion);
    const int64_t inputTick = std::max(mMovementInputs.lastReceivedTick(), mMovementInputs.lastProcessedTick());
    mPendingServerMotion = motion;
    mPendingServerMotionTick = inputTick + 1;
    mHasPendingServerMotion = true;
    if (inputTick >= 0)
        getMovementValidator().onMovementEffect((uint64_t) inputTick);

    SetActorMotionPacket packet;
    packet.mRuntimeActorId = (int64_t) getRuntimeId();
    packet.mMotion = motion;
    packet.mTick = inputTick < 0 ? 0 : (uint64_t) inputTick;
    owner.getNetworkHandler().send(getNetworkIdentifier(), packet, owner.getCodecContext());
}

void ServerPlayer::syncEffects() {
    if (mSender == nullptr)
        return;
    for (const auto &entry: getEffects().getAll()) {
        const MobEffectInstance &effect = entry.second;
        MobEffectPacket packet;
        packet.mRuntimeActorId = getRuntimeId();
        packet.mEvent = MobEffectPacket::Event::Add;
        packet.mEffectId = (int32_t) effect.mId;
        packet.mAmplifier = effect.mAmplifier;
        packet.mParticles = effect.mParticles;
        packet.mDuration = effect.mDuration;
        packet.mAmbient = effect.mAmbient;
        mSender->sendPacketTo(mId, packet);
    }
}

bool ServerPlayer::hasItemCooldown(const ItemStack &item, int64_t currentTick) const {
    return getItemCooldownRemaining(item, currentTick) > 0;
}

int ServerPlayer::getItemCooldownRemaining(const ItemStack &item, int64_t currentTick) const {
    if (item.isAir() || item.mDefinition == nullptr)
        return 0;

    const CooldownItemComponent *cooldown =
            ItemDataTable::getComponents(item.mDefinition->getIdentifier()).get<CooldownItemComponent>();
    const std::string category = (cooldown != nullptr && !cooldown->getCategory().empty())
                                         ? cooldown->getCategory()
                                         : item.mDefinition->getIdentifier();

    const auto it = mItemCooldowns.find(category);
    if (it == mItemCooldowns.end() || it->second <= currentTick)
        return 0;

    const int64_t remaining = it->second - currentTick;
    return remaining > std::numeric_limits<int>::max() ? std::numeric_limits<int>::max() : (int) remaining;
}

void ServerPlayer::startItemCooldown(const ItemStack &item, int64_t currentTick, int ticks) {
    if (item.isAir() || item.mDefinition == nullptr)
        return;

    const CooldownItemComponent *cooldown =
            ItemDataTable::getComponents(item.mDefinition->getIdentifier()).get<CooldownItemComponent>();
    const std::string category = (cooldown != nullptr && !cooldown->getCategory().empty())
                                         ? cooldown->getCategory()
                                         : item.mDefinition->getIdentifier();
    const int duration = ticks > 0 ? ticks : (cooldown != nullptr ? cooldown->getDurationTicks() : 0);
    if (duration <= 0)
        return;

    mItemCooldowns[category] = currentTick + duration;
    if (mSender == nullptr)
        return;

    PlayerStartItemCooldownPacket packet;
    packet.mItemCategory = category;
    packet.mCooldownDuration = duration;
    mSender->sendPacketTo(mId, packet);
}

void ServerPlayer::tickItemCooldowns(int64_t currentTick) {
    for (auto it = mItemCooldowns.begin(); it != mItemCooldowns.end();) {
        if (it->second <= currentTick)
            it = mItemCooldowns.erase(it);
        else
            ++it;
    }
}

Vector3i ServerPlayer::getSpawnStandPositionHere() const {
    const Vector3f &position = getPosition();
    return Vector3i((int32_t) std::floor(position.x), (int32_t) std::ceil(position.y),
                    (int32_t) std::floor(position.z));
}

void ServerPlayer::consumeOneHeldItem() {
    if (isCreative())
        return;

    ItemStack held = mInventory.getItemInHand();
    if (held.isAir())
        return;

    held.mCount -= 1;
    if (held.mCount <= 0)
        mInventory.setItemInHand(ItemStack::air());
    else
        mInventory.setItemInHand(std::move(held));

    getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, mInventory.getSelectedSlot());
}

void ServerPlayer::sendMessage(const std::string &message) {
    if (mSender == nullptr)
        return;

    TextPacket text;
    text.mType = TextPacket::Type::Raw;
    text.mMessage = message;
    mSender->sendPacketTo(mId, text);
}

void ServerPlayer::sendTranslation(const std::string &key, const std::vector<std::string> &parameters) {
    if (mSender == nullptr)
        return;

    TextPacket text;
    text.mType = TextPacket::Type::Translation;
    text.mMessage = key;
    text.mParameters = parameters;
    text.mNeedsTranslation = true;
    mSender->sendPacketTo(mId, text);
}

void ServerPlayer::sendTranslatable(const Translatable &translatable) {
    if (translatable.mClientSide)
        sendTranslation(translatable.mKey,
                        Localization::getInstance().clientParameters(translatable, getLocaleId()));
    else
        sendMessage(Localization::getInstance().resolveTranslatable(translatable, getLocaleId()));
}

void ServerPlayer::sendTip(const std::string &message) {
    if (mSender == nullptr)
        return;

    TextPacket text;
    text.mType = TextPacket::Type::Tip;
    text.mMessage = message;
    mSender->sendPacketTo(mId, text);
}

void ServerPlayer::sendPopup(const std::string &message) {
    if (mSender == nullptr)
        return;

    TextPacket text;
    text.mType = TextPacket::Type::Popup;
    text.mMessage = message;
    mSender->sendPacketTo(mId, text);
}

void ServerPlayer::sendTitle(const std::string &title, const std::string &subtitle, int32_t fadeInTime,
                             int32_t stayTime, int32_t fadeOutTime) {
    if (mSender == nullptr)
        return;

    SetTitlePacket times;
    times.mType = SetTitlePacket::Type::Times;
    times.mFadeInTime = fadeInTime;
    times.mStayTime = stayTime;
    times.mFadeOutTime = fadeOutTime;
    mSender->sendPacketTo(mId, times);

    if (!subtitle.empty()) {
        SetTitlePacket subtitlePacket;
        subtitlePacket.mType = SetTitlePacket::Type::Subtitle;
        subtitlePacket.mText = subtitle;
        mSender->sendPacketTo(mId, subtitlePacket);
    }

    SetTitlePacket titlePacket;
    titlePacket.mType = SetTitlePacket::Type::Title;
    titlePacket.mText = title;
    mSender->sendPacketTo(mId, titlePacket);
}

void ServerPlayer::sendTitleText(const std::string &text, bool json) {
    if (mSender == nullptr)
        return;

    SetTitlePacket packet;
    packet.mType = json ? SetTitlePacket::Type::TitleJson : SetTitlePacket::Type::Title;
    packet.mText = text;
    mSender->sendPacketTo(mId, packet);
}

void ServerPlayer::sendSubtitle(const std::string &text, bool json) {
    if (mSender == nullptr)
        return;

    SetTitlePacket packet;
    packet.mType = json ? SetTitlePacket::Type::SubtitleJson : SetTitlePacket::Type::Subtitle;
    packet.mText = text;
    mSender->sendPacketTo(mId, packet);
}

void ServerPlayer::sendActionBar(const std::string &text, bool json) {
    if (mSender == nullptr)
        return;

    SetTitlePacket packet;
    packet.mType = json ? SetTitlePacket::Type::ActionbarJson : SetTitlePacket::Type::Actionbar;
    packet.mText = text;
    mSender->sendPacketTo(mId, packet);
}

void ServerPlayer::setTitleTimes(int32_t fadeInTime, int32_t stayTime, int32_t fadeOutTime) {
    if (mSender == nullptr)
        return;

    SetTitlePacket packet;
    packet.mType = SetTitlePacket::Type::Times;
    packet.mFadeInTime = fadeInTime;
    packet.mStayTime = stayTime;
    packet.mFadeOutTime = fadeOutTime;
    mSender->sendPacketTo(mId, packet);
}

void ServerPlayer::clearTitle() {
    if (mSender == nullptr)
        return;

    SetTitlePacket packet;
    packet.mType = SetTitlePacket::Type::Clear;
    mSender->sendPacketTo(mId, packet);
}

bool ServerPlayer::setInputLocked(int32_t category, bool locked) {
    if (category < 0 || category >= 32)
        return false;
    const uint32_t bit = 1u << category;
    const uint32_t previous = mInputLocks;
    mInputLocks = locked ? (mInputLocks | bit) : (mInputLocks & ~bit);

    UpdateClientInputLocksPacket packet;
    packet.mLockComponentData = (int32_t) mInputLocks;
    if (mSender != nullptr)
        mSender->sendPacketTo(mId, packet);
    return mInputLocks != previous;
}

void ServerPlayer::setHudVisibility(bool hidden, const std::vector<int32_t> *elements) {
    SetHudPacket packet;
    packet.mVisibility = hidden ? SetHudPacket::HudVisibility::Hide : SetHudPacket::HudVisibility::Reset;
    if (elements != nullptr) {
        packet.mElements = *elements;
    } else {
        for (int32_t element = 0; element < HUD_ELEMENT_COUNT; ++element)
            packet.mElements.push_back(element);
    }
    for (const int32_t element: packet.mElements) {
        if (element >= 0 && element < HUD_ELEMENT_COUNT)
            mHiddenHudElements[element] = hidden;
    }

    if (mSender != nullptr)
        mSender->sendPacketTo(mId, packet);
}

void ServerPlayer::resetTitle() {
    if (mSender == nullptr)
        return;

    SetTitlePacket packet;
    packet.mType = SetTitlePacket::Type::Reset;
    mSender->sendPacketTo(mId, packet);
}

void ServerPlayer::awardAchievement(const std::string &id) {
    const Achievement::Entry *entry = Achievement::entry(id);
    if (entry == nullptr || mAchievements.count(id) != 0)
        return;
    for (const char *requirement: entry->prerequisites)
        if (!mAchievements.count(requirement))
            return;
    mAchievements.insert(id);
}

Tag ServerPlayer::saveNbt(const std::string &levelName) const {
    Tag data = Tag::ofCompound();

    data.putLong(FalconDataVersion::TAG, FalconDataVersion::CURRENT);
    data.putString("identifier", "minecraft:player");
    data.putLong("UniqueID", getUniqueId());
    const Vector3f &position = getPosition();
    const Vector3f &motion = getMotion();
    data.put(TAG_POS, floatList(position.x, position.y, position.z));
    data.put(TAG_MOTION, floatList(motion.x, motion.y, motion.z));
    const Vector3f rotation = getRotation();
    data.put(TAG_ROTATION, floatList(rotation.x, rotation.y, rotation.z));

    data.putFloat(TAG_HEALTH, getAttributes().get("minecraft:health"));
    data.putInt(TAG_AIR, getAirSupply());
    mWardenSpawnTracker.save(data);
    data.putString(TAG_LEVEL, levelName);
    data.putInt("DimensionId", Dimension::toId(getDimension()));
    data.putInt(TAG_GAME_MODE, mGameType);
    data.putInt(TAG_TIME_SINCE_REST, mTimeSinceRest);
    data.putBool("HasSeenCredits", mSeenEndCredits);
    if (!mAchievements.empty()) {
        Tag achievements = Tag::ofCompound();
        for (const std::string &earned: mAchievements)
            achievements.putByte(earned, 1);
        data.put("Achievements", std::move(achievements));
    }
    data.putLong(TAG_FIRST_PLAYED, mFirstPlayed == 0 ? currentTimeMillis() : mFirstPlayed);
    data.putLong(TAG_LAST_PLAYED, currentTimeMillis());
    data.putString(TAG_LAST_KNOWN_XUID, mXuid);
    data.putString(TAG_NAME, mName);

    // block position, dimension, then where the player stood
    if (mHasSpawnPoint) {
        const Vector3i block = mHasSpawnBlock ? mSpawnPoint
                                              : Vector3i(UNSET_SPAWN_COORDINATE, UNSET_SPAWN_COORDINATE,
                                                         UNSET_SPAWN_COORDINATE);
        data.putInt(TAG_SPAWN_BLOCK_X, block.x);
        data.putInt(TAG_SPAWN_BLOCK_Y, block.y);
        data.putInt(TAG_SPAWN_BLOCK_Z, block.z);
        data.putInt(TAG_SPAWN_DIMENSION, Dimension::toId(mSpawnDimension));
        data.putInt(TAG_SPAWN_X, mSpawnStandPosition.x);
        data.putInt(TAG_SPAWN_Y, mSpawnStandPosition.y);
        data.putInt(TAG_SPAWN_Z, mSpawnStandPosition.z);
        data.putString(TAG_SPAWN_LEVEL, mSpawnWorld);
    }

    data.putInt(TAG_FOOD_LEVEL, (int32_t) getFood());
    data.putFloat(TAG_FOOD_EXHAUSTION_LEVEL, getExhaustion());
    data.putFloat(TAG_FOOD_SATURATION_LEVEL, getSaturation());
    data.putInt(TAG_FOOD_TICK_TIMER, mFoodTickTimer);
    data.putShort(TAG_FIRE, (int16_t) getFireTicks());

    data.putInt(TAG_XP_LEVEL, mExperience.getXpLevel());
    data.putFloat(TAG_XP_PROGRESS, mExperience.getXpProgress());
    data.putInt(TAG_LIFETIME_XP_TOTAL, mExperience.getLifetimeTotalXp());

    Tag inventory = Tag::ofList(Tag::Type::Compound);

    for (int slot = 0; slot < PlayerInventory::CONTAINER_SIZE; slot++) {
        const ItemStack &item = mInventory.getItem(slot);
        if (!item.isAir())
            inventory.addToList(ItemStackNbt::write(item, slot));
    }

    for (int slot = 0; slot < PlayerInventory::ARMOR_SIZE; slot++) {
        const ItemStack &item = mInventory.getArmor(slot);
        if (!item.isAir())
            inventory.addToList(ItemStackNbt::write(item, PlayerInventory::CONTAINER_SIZE + slot));
    }

    if (!mInventory.getBodyArmor().isAir())
        inventory.addToList(ItemStackNbt::write(mInventory.getBodyArmor(), PlayerInventory::SAVED_BODY_SLOT));

    data.put(TAG_INVENTORY, inventory);
    data.put(TAG_OFF_INVENTORY, ItemStackNbt::write(mInventory.getOffhand(), 0));
    data.putInt(TAG_SELECTED_SLOT, mInventory.getSelectedSlot());

    const SimpleContainerInventory *enderChest = EnderChestInventoryStore::getInstance().find(getUniqueId());
    if (enderChest != nullptr)
        data.put(TAG_ENDER_ITEMS, enderChest->saveItems());
    else
        data.put(TAG_ENDER_ITEMS, Tag::ofList(Tag::Type::Compound));

    Tag activeEffects = Tag::ofList(Tag::Type::Compound);
    for (const auto &entry: getEffects().getAll()) {
        const MobEffectInstance &effect = entry.second;
        Tag value = Tag::ofCompound();
        value.putByte("Id", (int8_t) effect.mId);
        value.putInt("Duration", effect.mDuration);
        value.putByte("Amplifier", (int8_t) effect.mAmplifier);
        value.putByte("Ambient", effect.mAmbient ? 1 : 0);
        value.putByte("ShowParticles", effect.mParticles ? 1 : 0);
        activeEffects.addToList(std::move(value));
    }
    data.put(TAG_ACTIVE_EFFECTS, activeEffects);

    if (const auto *schema = getPropertySchema()) {
        Tag properties = mPropertyValues.toNbt(*schema);
        if (!properties.getKeys().empty())
            data.put("properties", std::move(properties));
    }

    data.put("DynamicProperties", serializeDynamicProperties(mDynamicProperties));
    saveTags(data);
    mRecipeUnlocks.save(data);
    FogStack::save(mFogStack, data);

    return data;
}

void ServerPlayer::loadNbt(const Tag &data, const PacketCodecContext &context) {
    const Tag *dynamicProperties = data.get("DynamicProperties");
    if (dynamicProperties != nullptr)
        deserializeDynamicProperties(*dynamicProperties, mDynamicProperties);

    if (data.getType() != Tag::Type::Compound)
        return;

    mPropertyValues = ActorPropertyValues();
    const auto *properties = data.get("properties");
    if (const auto *schema = getPropertySchema(); properties != nullptr && properties->isCompound() && schema != nullptr)
        mPropertyValues.loadNbt(*properties, *schema);

    if (data.contains("UniqueID"))
        setUniqueId(data.getLong("UniqueID"));

    loadTags(data);
    mRecipeUnlocks.load(data);
    mWardenSpawnTracker.load(data);
    FogStack::load(mFogStack, data);

    const Vector3f position = getPosition();
    setPosition(Vector3f(listValue(data, TAG_POS, 0, position.x), listValue(data, TAG_POS, 1, position.y),
                         listValue(data, TAG_POS, 2, position.z)));

    setMotion(Vector3f(listValue(data, TAG_MOTION, 0, 0.0f), listValue(data, TAG_MOTION, 1, 0.0f),
                       listValue(data, TAG_MOTION, 2, 0.0f)));

    setRotation(Vector3f(listValue(data, TAG_ROTATION, 0, 0.0f), listValue(data, TAG_ROTATION, 1, 0.0f),
                         listValue(data, TAG_ROTATION, 2, 0.0f)));

    setDimension(Dimension::fromId(data.getInt("DimensionId", 0)));

    const float storedHealth = data.getFloat(TAG_HEALTH, 20.0f);
    getAttributes().set("minecraft:health", storedHealth);
    setAirSupply(std::clamp(data.getInt(TAG_AIR, MAX_AIR_SUPPLY), -20, MAX_AIR_SUPPLY));
    mGameType = data.getInt(TAG_GAME_MODE, mGameType);
    mTimeSinceRest = data.getInt(TAG_TIME_SINCE_REST, mTimeSinceRest);
    mSeenEndCredits = data.getBool("HasSeenCredits");
    mAchievements.clear();
    const Tag *achievements = data.get("Achievements");
    if (achievements != nullptr && achievements->isCompound()) {
        const std::vector<std::string> &ids = achievements->getKeys();
        const std::vector<Tag> &flags = achievements->getValues();
        for (size_t index = 0; index < ids.size() && index < flags.size(); ++index)
            if (flags[index].asByte() != 0)
                mAchievements.insert(ids[index]);
    }
    mFirstPlayed = data.getLong(TAG_FIRST_PLAYED, 0);

    mHasSpawnPoint = data.contains(TAG_SPAWN_BLOCK_X) || data.contains(TAG_SPAWN_X);
    if (mHasSpawnPoint) {
        const Vector3i stand(data.getInt(TAG_SPAWN_X, 0), data.getInt(TAG_SPAWN_Y, 0), data.getInt(TAG_SPAWN_Z, 0));
        // older saves only kept the bed head, in SpawnX/Y/Z
        mSpawnPoint = data.contains(TAG_SPAWN_BLOCK_X)
                              ? Vector3i(data.getInt(TAG_SPAWN_BLOCK_X, 0), data.getInt(TAG_SPAWN_BLOCK_Y, 0),
                                         data.getInt(TAG_SPAWN_BLOCK_Z, 0))
                              : stand;
        mSpawnStandPosition = data.contains(TAG_SPAWN_X) ? stand : mSpawnPoint;
        const int32_t dimension = data.getInt(TAG_SPAWN_DIMENSION, 0);
        mSpawnDimension = Dimension::fromId(dimension);
        // INT_MIN block: a /spawnpoint spawn; INT_MIN everywhere in dimension 3: no spawn
        mHasSpawnBlock = mSpawnPoint.x != UNSET_SPAWN_COORDINATE;
        if (!mHasSpawnBlock)
            mSpawnPoint = mSpawnStandPosition;
        if (dimension == UNSET_SPAWN_DIMENSION || mSpawnStandPosition.x == UNSET_SPAWN_COORDINATE)
            mHasSpawnPoint = false;
    }
    mSpawnWorld = data.getString(TAG_SPAWN_LEVEL, data.getString(TAG_LEVEL, std::string()));
    setFireTicks(std::clamp((int) data.getShort(TAG_FIRE, 0), 0, 32767));

    setFood((float) data.getInt(TAG_FOOD_LEVEL, (int32_t) getFood()));
    setExhaustion(data.getFloat(TAG_FOOD_EXHAUSTION_LEVEL, getExhaustion()));
    setSaturation(data.getFloat(TAG_FOOD_SATURATION_LEVEL, getSaturation()));
    setFoodTickTimer(data.getInt(TAG_FOOD_TICK_TIMER, mFoodTickTimer));

    mExperience.setXpAndProgress(data.getInt(TAG_XP_LEVEL, 0), data.getFloat(TAG_XP_PROGRESS, 0.0f));
    mExperience.setLifetimeTotalXp(data.getInt(TAG_LIFETIME_XP_TOTAL, 0));
    syncExperience();

    mInventory.clear();

    const Tag *inventory = data.get(TAG_INVENTORY);
    if (inventory != nullptr && inventory->getType() == Tag::Type::List) {
        for (const Tag &entry: inventory->getList()) {
            const int slot = ItemStackNbt::readSlot(entry);
            if (slot < 0)
                continue;

            ItemStack item = ItemStackNbt::read(entry, context);
            if (item.isAir())
                continue;

            if (slot < PlayerInventory::CONTAINER_SIZE)
                mInventory.setItem(slot, std::move(item));
            else if (slot < PlayerInventory::SAVED_SIZE)
                mInventory.setArmor(slot - PlayerInventory::CONTAINER_SIZE, std::move(item));
            else if (slot == PlayerInventory::SAVED_BODY_SLOT)
                mInventory.setBodyArmor(std::move(item));
        }
    }

    const Tag *offhand = data.get(TAG_OFF_INVENTORY);
    if (offhand != nullptr && offhand->getType() == Tag::Type::Compound)
        mInventory.setOffhand(ItemStackNbt::read(*offhand, context));

    mInventory.setSelectedSlot(data.getInt(TAG_SELECTED_SLOT, 0));

    SimpleContainerInventory &enderChest = EnderChestInventoryStore::getInstance().get(getUniqueId());
    enderChest.clear();

    const Tag *enderItems = data.get(TAG_ENDER_ITEMS);
    if (enderItems != nullptr && enderItems->getType() == Tag::Type::List)
        enderChest.loadItems(*enderItems, context);

    getEffects().clear();
    const Tag *activeEffects = data.get(TAG_ACTIVE_EFFECTS);
    if (activeEffects != nullptr && activeEffects->getType() == Tag::Type::List) {
        for (const Tag &value: activeEffects->getList()) {
            if (value.getType() != Tag::Type::Compound)
                continue;
            const int id = value.getByte("Id", 0);
            if (!isKnownMobEffect(id))
                continue;
            MobEffectInstance effect;
            effect.mId = (MobEffectId) id;
            effect.mDuration = value.getInt("Duration", 0);
            // a byte on disk; /effect goes up to 255
            effect.mAmplifier = (uint8_t) value.getByte("Amplifier", 0);
            effect.mAmbient = value.getByte("Ambient", 0) != 0;
            effect.mParticles = value.getByte("ShowParticles", 1) != 0;
            effect.mInfinite = effect.mDuration < 0;
            addEffect(effect);
        }
    }
    getAttributes().setClamped("minecraft:health", storedHealth);
}

// FilterProfanity defaults to true; a debug timeout counts only above 0
void ServerPlayer::readSyncedClientOptions(const std::string &clientData) {
    mProfanityFilterEnabled = ConnectionRequest::findJsonBool(clientData, "FilterProfanity", true);
    mTextFilteringDebugTimeout = ConnectionRequest::findJsonInt(clientData, "TextFilteringDebugTimeoutMilliSeconds", 0);
}

void ServerPlayer::recordCamera(const CameraInstructionPacket &packet) {
    mCameraState.mPresent = true;
    const std::vector<CameraPreset> &presets = CameraPresetRegistry::getPresets();
    const int32_t preset = packet.mSetInstruction.mPresetRuntimeId;
    if (packet.mHasSetInstruction && preset >= 0 && (size_t) preset < presets.size())
        mCameraState.mPreset = presets[(size_t) preset].mIdentifier;
    if (packet.mHasClear && packet.mClear)
        mCameraState.mPreset = "minecraft:first_person";
}

int32_t ServerPlayer::takeDeathExperience(ServerNetworkHandler &owner) {
    if (mDeathExperienceTaken || isCreative()
        || owner.getWorldFor(*this).getOverworld().getGameRules().getBool("keepinventory"))
        return 0;
    mDeathExperienceTaken = true;
    return getExperience().getXpDropAmount();
}

void ServerPlayer::clearSculkCatalystState() {
    mDeathExperienceTaken = false;
    _clearSculkCatalystDeathMarker();
}
