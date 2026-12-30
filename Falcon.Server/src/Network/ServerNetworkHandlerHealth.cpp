#include "Network/ServerNetworkHandler.h"
#include "Network/ServerNetworkHandlerState.h"
#include "Network/Handler/InventoryHandler.h"

#include "World/Level/Vibration/GameEvent.h"
#include "World/Actor/Component/ActorInWallDetectionComponent.h"
#include "World/Actor/Mob/Hostile/WitherActor.h"
#include "World/Actor/DamageCause.h"
#include "World/Actor/Definition/KnockbackRules.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ArmorProtection.h"
#include "World/Actor/RideSystem.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/Block.h"
#include "World/Level/Block/BlockData.h"
#include "World/Level/Block/BlockShape.h"
#include "World/Level/Block/BedBlock.h"
#include "World/Level/Block/RespawnAnchorBlock.h"
#include "Core/Debug/BedrockLog.h"
#include "Core/Event/GameEvents.h"
#include "Core/Math/MathConstants.h"
#include "World/Actor/Mob/MobEquipment.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Inventory/TemporaryContainer.h"
#include "World/Item/DamageAbsorption.h"
#include "World/Item/ItemData.h"
#include "World/Item/ItemDurability.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Item/ItemProperties.h"
#include "World/Item/TotemItem.h"
#include "World/Actor/MobEffect.h"
#include "World/Level/Level.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Protocol/Packets/ActorEventPacket.h"
#include "Protocol/Packets/DeathInfoPacket.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "Protocol/Packets/MovePlayerPacket.h"
#include "Protocol/Packets/RespawnPacket.h"
#include "Protocol/Packets/SetActorDataPacket.h"
#include "Protocol/Packets/SetHealthPacket.h"
#include "Protocol/Types/StartGameTypes.h"
#include "World/Actor/Movement/MovementConstants.h"
#include "World/Actor/Movement/PostImpulseFallDamageSystem.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

namespace {
    using MovementPhysics::PLAYER_BASE_OFFSET;
    const float BED_HEIGHT = 0.5625f;
    const float THROW_SPEED = 0.3f;
    const int THROW_PICKUP_DELAY = 40;
    const float ITEM_DROP_HEIGHT = 1.3f;
    const float EYE_HEIGHT_FACTOR = 0.9f;
    const float SUFFOCATION_DAMAGE = 2.0f;
    const int32_t SUFFOCATION_DELAY_TICKS = 6;
    const float LEAST_DIFFERENCE = 0.00001f;
    const float EXTRA_KNOCKBACK_HORIZONTAL = 0.4f;
    const float EXTRA_KNOCKBACK_VERTICAL = 0.1f;
    const float EXTRA_KNOCKBACK_SHARE = 0.1f;
    const float EXTRA_KNOCKBACK_SELF_SLOWDOWN = 0.6f;
    const char *const THORNS_DEATH_KEY = "death.attack.thorns";
    const float THORNS_CHANCE_PER_LEVEL = 0.15f;
    // above these levels thorns no longer roll their damage
    const int32_t THORNS_ROLLED_LEVELS = 10;
    const int32_t THORNS_MOST_ROLLED = 4;
    const int32_t THORNS_STRIKE_WEAR = 3;

    KnockbackPreset hitPreset(ServerNetworkHandler &owner, Actor &damager, Actor &victim, float level, float damage,
                              float &awayX, float &awayZ) {
        KnockbackPreset preset;
        KnockbackRules::select(owner, damager, victim, preset);
        if (preset.mAlongHit)
            KnockbackRules::aim(damager, victim, preset, awayX, awayZ);
        float share = 1.0f;
        if (preset.mExtraMultiplies && level > 0.0f)
            share += level * EXTRA_KNOCKBACK_SHARE;
        if (preset.mScalesWithDamage)
            share *= std::max(1.0f, std::sqrt(std::max(0.0f, damage)));
        preset.mHorizontalPower *= share;
        preset.mVerticalPower *= share;
        return preset;
    }

    bool isDamageDisabledByGameRule(const GameRules &rules, const ActorDamageSource &source) {
        if (DamageCause::isFall(source) || source.mDeathMessageKey.rfind("death.fell.", 0) == 0)
            return !rules.getBool("falldamage");

        if (DamageCause::isFire(source))
            return !rules.getBool("firedamage");

        if (DamageCause::matches("drowning", source) || DamageCause::matches("suffocation", source))
            return !rules.getBool("drowningdamage");

        if (DamageCause::matches("freezing", source))
            return !rules.getBool("freezedamage");

        return false;
    }

    // the body slot counts too: a player gets one from commands
    std::array<const ItemStack *, DamageAbsorption::SLOT_COUNT> absorptionSlots(const PlayerInventory &inventory) {
        return {
                &inventory.getArmor(PlayerInventory::ARMOR_HEAD), &inventory.getArmor(PlayerInventory::ARMOR_TORSO),
                &inventory.getArmor(PlayerInventory::ARMOR_LEGS), &inventory.getArmor(PlayerInventory::ARMOR_FEET),
                &inventory.getBodyArmor()};
    }

    bool absorbWithArmorSlot(ServerNetworkHandler &owner, ServerPlayer &player, float amount,
                             const ActorDamageSource &source) {
        PlayerInventory &inventory = player.getInventory();
        const auto slots = absorptionSlots(inventory);
        const int slot = DamageAbsorption::findSlot(slots, source);
        if (slot < 0)
            return false;

        // absorbed whether or not Unbreaking spares the item
        ItemStack item = *slots[(size_t) slot];
        if (!ItemDurability::apply(&player, item, DamageAbsorption::wearOf(amount)))
            return true;

        if (item.isAir())
            owner.playLevelSound(owner.getLevelFor(player), LevelSoundEvent::BREAK, player.getPosition(),
                                 "minecraft:player");
        if (slot < PlayerInventory::ARMOR_SIZE) {
            inventory.setArmor(slot, std::move(item));
            player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Armor, slot);
        } else {
            inventory.setBodyArmor(std::move(item));
        }
        InventoryHandler::sendArmorContent(owner, player);
        return true;
    }
}

void ServerNetworkHandler::_sendHealth(ServerPlayer &player) {
    SetHealthPacket health;
    health.mHealth = (int32_t) std::ceil(player.getHealth());

    mNetworkHandler->send(player.getNetworkIdentifier(), health, mCodecContext);

    _sendAttributes(player);
}

void ServerNetworkHandler::_handleFallDamage(ServerPlayer &player, const Block *supportBlock) {
    // allowed to fly is enough, on the wing or not
    if (player.isFlying() || player.canToggleFlight() || player.isDead())
        return;

    const float multiplier = supportBlock == nullptr ? 1.0f : supportBlock->getFallDistanceMultiplier();
    float damage = player.computeFallDamage(PostImpulseFallDamageSystem::fallDistance(player) * multiplier);
    if (supportBlock != nullptr) {
        const std::optional<float> blockDamage = supportBlock->getFallDamage(player, damage);
        if (blockDamage.has_value())
            damage = std::max(0.0f, *blockDamage);
    }

    if (damage < 1.0f)
        return;

    hurt(player, damage, ActorDamageSource::environment("death.fell.accident.generic", player.getName()));
}

void ServerNetworkHandler::_handleVoidDamage(ServerPlayer &player) {
    if (!player.isSpawned() || player.isDead())
        return;

    if (player.getPosition().y > (float) (LevelChunk::MIN_Y - 16))
        return;

    hurt(player, 10.0f, ActorDamageSource::environment("death.attack.outOfWorld", player.getName()));
}

bool ServerNetworkHandler::_isInWall(Level &level, const Vector3f &point) {
    const int32_t blockX = (int32_t) std::floor(point.x);
    const int32_t blockY = (int32_t) std::floor(point.y);
    const int32_t blockZ = (int32_t) std::floor(point.z);

    if (blockY < level.getMinY() || blockY > level.getMaxY())
        return false;

    const BlockState *state = level.peekBlockPtr(blockX, blockY, blockZ);
    if (state == nullptr)
        return false;

    const BlockData *data = BlockDataTable::find(state->mName.c_str());
    if (data == nullptr || !data->mSolid || data->mTransparent)
        return false;

    return BlockShape::isPositionInside(*state, blockX, blockY, blockZ, point.x, point.y, point.z);
}

bool ServerNetworkHandler::_suffocates(Actor &actor, const Vector3f &breathingPoint) {
    const entt::handle entity = actor.getLevelEntity();
    if (!entity)
        return false;
    if (!_isInWall(getLevelFor(actor), breathingPoint)) {
        entity.remove<ActorInWallDetectionComponent>();
        return false;
    }
    return ++entity.get_or_emplace<ActorInWallDetectionComponent>().mTicksInWall > SUFFOCATION_DELAY_TICKS;
}

void ServerNetworkHandler::_handleSuffocationDamage(ServerPlayer &player) {
    if (!player.isSpawned() || player.isDead())
        return;

    const int32_t gameType = player.getGameType();
    if (gameType == (int32_t) GameType::Creative || gameType == (int32_t) GameType::Spectator)
        return;

    Vector3f eyes = player.getPosition();
    eyes.y += player.getPoseHeight() * EYE_HEIGHT_FACTOR;
    if (!_suffocates(player, eyes))
        return;

    hurt(player, SUFFOCATION_DAMAGE, ActorDamageSource::environment("death.attack.inWall", player.getName()));
}

bool ServerNetworkHandler::allowHit(Actor &victim, const ActorDamageSource &source, float &amount,
                                    int32_t &immunityTicks, HitKnockback &knockback) {
    EventSignal<ActorDamageBeforeEvent> &damage = mEventBus.before().mActorDamage;
    if (!damage.hasSubscribers())
        return true;

    Actor *damager = source.mDamager != nullptr ? source.mDamager : source.mAttacker;
    if (source.mKnocksBack && damager && damager != &victim && !knockback.mOverridden) {
        // expose the primary push without turning a read into an override of the later sprint bonus
        float awayX = 0.0f, awayZ = 0.0f;
        const auto preset = hitPreset(*this, *damager, victim, source.mKnockbackLevel, amount, awayX, awayZ);
        knockback.mHorizontal = preset.mHorizontalPower;
        knockback.mVertical = preset.mVerticalPower;
    }
    ActorDamageBeforeEvent event(victim, source, amount, knockback, immunityTicks);
    damage.emit(event);
    amount = event.mDamage;
    if (event.isCancelled() || !(amount >= 0.0f))
        return false;
    // projectiles and other indirect attacks apply their own push after damage
    if (!source.mKnocksBack && source.mAttacker != nullptr && knockback.mOverridden)
        victim.setKnockbackOverride(knockback.mHorizontal, knockback.mVertical);
    return true;
}

DamageResult ServerNetworkHandler::hurt(ServerPlayer &player, float amount, const ActorDamageSource &source) {
    const std::string &key = source.mDeathMessageKey;
    // a hit for nothing still lands: the player flinches and is pushed, health untouched
    if (!player.isSpawned() || player.isDead() || player.isWatchingEndCredits() || amount < 0.0f)
        return DamageResult::Ignored;

    const int32_t gameType = player.getGameType();
    if (gameType == (int32_t) GameType::Creative || gameType == (int32_t) GameType::Spectator)
        return DamageResult::Ignored;

    // out of reach too while the loading screen of a dimension change is up
    if ((player.isSpawnInvulnerable() || player.isAwaitingDimensionAck()) && key != "death.attack.suicide")
        return DamageResult::Ignored;

    // on peaceful nothing but a player hurts a player: no flinch, no push
    const Difficulty difficulty = mProperties.getDifficulty();
    if (difficulty == Difficulty::Peaceful && source.mAttacker != nullptr && !source.mAttacker->isPlayer())
        return DamageResult::Ignored;

    if (isDamageDisabledByGameRule(getWorldFor(player).getOverworld().getGameRules(), source))
        return DamageResult::Ignored;

    // a mob's own hit, its evoker fangs, or its projectile when that scales: the game scales it before the
    // invulnerability window and armor
    const float unscaledAmount = amount;
    const MobActor *mobAttacker = dynamic_cast<const MobActor *>(source.mAttacker);
    if (mobAttacker != nullptr && (!source.mProjectile || source.mScalesWithDifficulty))
        amount = DamageCause::scaleForDifficulty(amount, difficulty);

    if (mScriptEngine.beforeEntityHurt(player, amount, source) || amount < 0.0f)
        return DamageResult::Ignored;

    if (source.mAttacker != nullptr && source.mAttacker != &player) {
        player.recordHurtBy(source.mAttacker->getRuntimeId(), mCurrentTick);
        if (ServerPlayer *attacker = dynamic_cast<ServerPlayer *>(source.mAttacker))
            attacker->recordAttacked(player.getRuntimeId(), mCurrentTick);
        else if (MobActor *mob = dynamic_cast<MobActor *>(source.mAttacker))
            mob->setLastHurtMob(player.getRuntimeId(), mCurrentTick);
    }

    int32_t immunityTicks = Actor::HIT_IMMUNITY_TICKS;
    HitKnockback knockback;
    const auto mitigated = [&](float damage) {
        const auto &armor = player.getInventory().getArmorContents();
        damage = ArmorProtection::apply(armor.data(), armor.size(), damage, source);
        return DamageCause::isReducedByResistance(source) ? player.resistDamage(damage) : damage;
    };
    // Do not offer an immune hit to plugins. Absorbing equipment compares raw damage, ordinary armor
    // compares mitigated damage. Keep the final check below since listeners can change either value.
    const auto immune = [&]() {
        if (player.getNoDamageTicks() <= 0 || DamageCause::ignoresHurtTime(source))
            return false;
        const float last = player.getLastDamageAmount();
        if (amount <= last)
            return true;
        return mitigated(amount) - last <= LEAST_DIFFERENCE
               && DamageAbsorption::findSlot(absorptionSlots(player.getInventory()), source) < 0;
    };
    if (mEventBus.before().mActorDamage.hasSubscribers() && !immune()
        && !allowHit(player, source, amount, immunityTicks, knockback))
        return DamageResult::Ignored;

    // no invulnerability window after it: every hit wears the shield
    if (player.blockWithShield(*this, unscaledAmount, source))
        return DamageResult::Blocked;

    if (player.isSleeping()) {
        if (DamageCause::matches("suffocation", source))
            return DamageResult::Ignored;
        stopSleep(player);
    }

    const bool cooling = player.getNoDamageTicks() > 0 && !DamageCause::ignoresHurtTime(source);

    // a worn minecraft:damage_absorption item takes what is left of the hit, all of it: before armor and
    // effects, whatever the cause bypasses
    const float remaining = cooling ? amount - player.getLastDamageAmount() : amount;
    if (remaining > 0.0f && absorbWithArmorSlot(*this, player, remaining, source)) {
        player.setNoDamageTicks(immunityTicks);
        player.setLastDamageAmount(amount);
        _broadcastEntityEvent(player, (uint8_t) EntityEventType::HurtAnimation);
        knockBackFrom(player, source, amount, knockback);
        InfestedMobEffect::onHurt(*this, player);
        return DamageResult::Absorbed;
    }

    const float rawAmount = amount;
    amount = mitigated(amount);

    // in the window after a hit only a stronger one lands, for the difference
    const float landedAmount = amount;
    if (cooling) {
        amount -= player.getLastDamageAmount();
        if (amount <= LEAST_DIFFERENCE) {
            InfestedMobEffect::onHurt(*this, player);
            return DamageResult::Ignored;
        }
    }
    player.setNoDamageTicks(immunityTicks);
    player.setLastDamageAmount(landedAmount);
    InfestedMobEffect::onHurt(*this, player);

    if (amount > 0.0f && player.getHealth() - amount < 1.0f && key != "death.attack.outOfWorld"
        && key != "death.attack.suicide" && TotemItem::consume(*this, player))
        return DamageResult::Dealt;

    const float health = player.reduceHealth(amount);
    InventoryHandler::revealHiddenArmor(*this, player);

    EntityHurtAfterEvent hurtEvent(player, amount, key);
    mEventBus.after().mEntityHurt.emit(hurtEvent);
    mScriptEngine.onEntityHurt(player, amount, source);

    if (health <= 0.0f) {
        mFatalSource = &source;
        killPlayer(player, key, source.mDeathMessageParameters);
        mFatalSource = nullptr;
        return DamageResult::Dealt;
    }

    player.wearArmor(*this, rawAmount, source);
    strikeThorns(player, source);
    knockBackFrom(player, source, amount, knockback);

    // a burning mob's own hit, never its projectile
    if (source.mAttacker != nullptr && !source.mProjectile
        && player.catchFireFrom(*source.mAttacker, difficulty))
        _sendEntityData(player);

    _sendHealth(player);
    _broadcastEntityEvent(player, (uint8_t) EntityEventType::HurtAnimation);
    // with the hurt event, from the one hurt
    getLevelFor(player).postGameEvent(GameEvents::ENTITY_DAMAGE, player.getPosition(), &player);
    return DamageResult::Dealt;
}

void ServerNetworkHandler::knockBackFrom(Actor &victim, const ActorDamageSource &source, float damage,
                                        const HitKnockback &knockback) {
    Actor *damager = source.mDamager != nullptr ? source.mDamager : source.mAttacker;
    if (!source.mKnocksBack || damager == nullptr || damager == &victim)
        return;

    const Vector3f from = damager->getPosition();
    // a player is pushed away from the one who hit it as that one sees it
    const Vector3f at = victim.isPlayer() && damager->isPlayer()
                                ? static_cast<const ServerPlayer &>(victim).getShownPosition()
                                : victim.getPosition();
    const float level = source.mKnockbackLevel;
    float awayX = at.x - from.x;
    float awayZ = at.z - from.z;

    const KnockbackPreset preset = hitPreset(*this, *damager, victim, level, damage, awayX, awayZ);
    if (knockback.mOverridden)
        victim.setKnockbackOverride(knockback.mHorizontal, knockback.mVertical);
    else
        victim.clearKnockbackOverride();
    victim.knockBack(awayX, awayZ, preset.mHorizontalPower, preset.mVerticalPower,
                     preset.mVerticalVelocityCap, preset.mSlowdownScale);

    if (level > 0.0f && !preset.mExtraMultiplies) {
        awayX = at.x - from.x;
        awayZ = at.z - from.z;
        // a mob pushes where it faces and loses speed at it
        if (!damager->isPlayer()) {
            const float yaw = damager->getRotation().y * MathConstants::DEGREES_TO_RADIANS_F;
            awayX = -std::sin(yaw);
            awayZ = std::cos(yaw);
            Vector3f motion = damager->getMotion();
            motion.x *= EXTRA_KNOCKBACK_SELF_SLOWDOWN;
            motion.z *= EXTRA_KNOCKBACK_SELF_SLOWDOWN;
            damager->setMotion(motion);
        }
        const KnockbackPreset usual{};
        victim.knockBack(awayX, awayZ, EXTRA_KNOCKBACK_HORIZONTAL * level, EXTRA_KNOCKBACK_VERTICAL * level,
                         usual.mVerticalVelocityCap, usual.mSlowdownScale);
    }
    if (knockback.mOverridden)
        victim.clearKnockbackOverride();
    sendActorMotion(victim);
}

void ServerNetworkHandler::strikeThorns(Actor &victim, const ActorDamageSource &source) {
    Actor *attacker = source.mAttacker;
    if (attacker == nullptr || attacker == &victim || source.mProjectile || DamageCause::matches("thorns", source))
        return;

    ServerPlayer *player = dynamic_cast<ServerPlayer *>(&victim);
    MobActor *mob = dynamic_cast<MobActor *>(&victim);
    if (player == nullptr && mob == nullptr)
        return;

    // each piece on its own: it wears whether or not it strikes
    bool worn = false;
    const int32_t count = player != nullptr ? PlayerInventory::ARMOR_SIZE : MobEquipment::BODY - MobEquipment::HEAD + 1;
    for (int32_t index = 0; index < count; ++index) {
        ItemStack piece = player != nullptr ? player->getInventory().getArmor(index)
                                            : mob->getEquipment().getSlot(MobEquipment::HEAD + index);
        const int32_t level = ItemEnchantments::getLevel(piece, EnchantmentIds::THORNS);
        if (level <= 0)
            continue;

        const bool strikes = (float) level * THORNS_CHANCE_PER_LEVEL > (float) std::rand() / ((float) RAND_MAX + 1.0f);
        if (strikes && attacker->isAlive()) {
            const float damage = (float) (level > THORNS_ROLLED_LEVELS ? level - THORNS_ROLLED_LEVELS
                                                                      : 1 + std::rand() % THORNS_MOST_ROLLED);
            const ActorDamageSource thorns = ActorDamageSource::attack(THORNS_DEATH_KEY, attacker->getName(), victim,
                                                                       victim.getName(), victim.getPosition());
            if (auto *struckPlayer = dynamic_cast<ServerPlayer *>(attacker))
                hurt(*struckPlayer, damage, thorns);
            else if (auto *struck = dynamic_cast<ServerActor *>(attacker))
                damageActor(*struck, damage, thorns);
        }
        if (!ItemDurability::apply(player, piece, strikes ? THORNS_STRIKE_WEAR : 1, true, &mEventBus))
            continue;

        worn = true;
        if (player != nullptr)
            player->getInventory().setArmor(index, std::move(piece));
        else
            mob->getEquipment().setSlot(MobEquipment::HEAD + index, std::move(piece));
    }
    if (!worn)
        return;

    if (player != nullptr) {
        player->getInventoryManager().syncContents(InventoryManager::InventoryId::Armor);
        InventoryHandler::sendArmorContent(*this, *player);
    } else {
        mob->getEquipment().broadcast(*this, *mob);
    }
}

void ServerNetworkHandler::killPlayer(ServerPlayer &player, const std::string &deathMessageKey,
                                      const std::vector<std::string> &deathMessageParameters) {
    if (player.isDead())
        return;

    stopSleep(player);
    if (player.isRiding())
        RideSystem::dismount(*this, player, false);
    RideSystem::ejectAll(*this, player);
    const MobEffectDeathEffects effects(player);
    player.kill();
    effects.apply(*this, player);
    player.setOnFire(false);
    _sendEntityData(player);

    EntityDieAfterEvent dieEvent(player, deathMessageKey);
    mEventBus.after().mEntityDie.emit(dieEvent);
    if (mFatalSource != nullptr)
        mScriptEngine.onEntityDie(player, *mFatalSource);
    else
        mScriptEngine.onEntityDie(player, ActorDamageSource::environment(deathMessageKey, player.getName()));

    player.getInventoryManager().onCurrentWindowRemove();
    player.getInventoryManager().closeVirtualContainer(VirtualContainerCloseReason::PlayerDied);

    if (mFatalSource != nullptr && WitherActor::isWitherDamage(*this, *mFatalSource))
        WitherActor::leaveWitherRose(*this, player);

    // heard before the experience drops: a sculk catalyst near takes it
    getLevelFor(player).postGameEvent(GameEvents::ENTITY_DIE, player.getPosition(), &player);

    const GameRules &rules = getWorldFor(player).getOverworld().getGameRules();
    const bool ruleKeepsInventory = rules.getBool("keepinventory");

    const std::string key = deathMessageKey.empty() ? "death.attack.generic" : deathMessageKey;
    const std::vector<std::string> parameters = deathMessageParameters.empty()
                                                        ? std::vector<std::string>{player.getName()}
                                                        : deathMessageParameters;

    std::string deathMessage = key;
    EventSignal<PlayerDeathBeforeEvent> &death = mEventBus.before().mPlayerDeath;
    if (!death.hasSubscribers()) {
        if (!ruleKeepsInventory) {
            _dropInventoryOnDeath(player);
            _dropExperienceOnDeath(player, player.isCreative() ? 0 : player.getExperience().getXpDropAmount());
        }
    } else {
        _killPlayerWithListeners(death, player, deathMessage, ruleKeepsInventory);
    }

    player.clearSculkCatalystState();
    _sendHealth(player);
    _broadcastEntityEvent(player, (uint8_t) EntityEventType::DeathAnimation);

    if (rules.getBool("showdeathmessages")) {
        if (deathMessage == key)
            broadcastTranslation(key, parameters);
        else if (!deathMessage.empty())
            broadcastSystemMessage(deathMessage);
    }

    const Vector3f spawn = getWorldFor(player).getOverworld().getSpawnPositionForPlayer();

    // two-step respawn: "searching" now, the final position with "ready" in _respawnPlayer
    // once the client asks to respawn
    RespawnPacket respawn;
    respawn.mPosition = Vector3f(spawn.x, spawn.y + PLAYER_BASE_OFFSET, spawn.z);
    respawn.mState = RespawnPacket::State::ServerSearching;
    respawn.mRuntimeActorId = player.getRuntimeId();
    mNetworkHandler->send(player.getNetworkIdentifier(), respawn, mCodecContext);

    DeathInfoPacket info;
    info.mCauseAttackName = key;
    info.mMessageList = parameters;
    mNetworkHandler->send(player.getNetworkIdentifier(), info, mCodecContext);

    LOG_INFO(LogAreaID::Server, "%s died", player.getName().c_str());
}

// the death of a player listeners hear: they see what will drop and whether the player keeps it, and change it
void ServerNetworkHandler::_killPlayerWithListeners(EventSignal<PlayerDeathBeforeEvent> &death, ServerPlayer &player,
                                                    std::string &deathMessage, bool ruleKeepsInventory) {
    PlayerInventory &inventory = player.getInventory();

    // the inventory as it was, given back when a plugin keeps it after the rule dropped it
    std::vector<ItemStack> items, armor;
    for (int slot = 0; slot < PlayerInventory::CONTAINER_SIZE; ++slot)
        items.push_back(inventory.getItem(slot));
    for (int slot = 0; slot < PlayerInventory::ARMOR_SIZE; ++slot)
        armor.push_back(inventory.getArmor(slot));
    const ItemStack offhand = inventory.getOffhand();
    const ItemStack bodyArmor = inventory.getBodyArmor();

    DropCapture capture;
    if (!ruleKeepsInventory) {
        DropCapture *previous = setDropCapture(&capture);
        _dropInventoryOnDeath(player);
        setDropCapture(previous);
    }

    bool keepInventory = ruleKeepsInventory;
    bool keepExperience = ruleKeepsInventory;
    int32_t experience = player.isCreative() || player.isDeathExperienceTaken() ? 0 : player.getExperience().getXpDropAmount();
    PlayerDeathBeforeEvent event(player, deathMessage, capture.mItems, experience, keepInventory, keepExperience);
    death.emit(event);

    if (keepInventory && !ruleKeepsInventory) {
        for (int slot = 0; slot < PlayerInventory::CONTAINER_SIZE; ++slot)
            inventory.setItem(slot, items[(size_t) slot]);
        for (int slot = 0; slot < PlayerInventory::ARMOR_SIZE; ++slot)
            inventory.setArmor(slot, armor[(size_t) slot]);
        inventory.setOffhand(offhand);
        inventory.setBodyArmor(bodyArmor);
        _sendInventory(player);
    } else if (!keepInventory) {
        if (ruleKeepsInventory) {
            // clear the inventory even if a plugin supplied its own drops, including an empty list
            DropCapture kept;
            DropCapture *previous = setDropCapture(&kept);
            _dropInventoryOnDeath(player);
            setDropCapture(previous);
            if (!event.mDropsReplaced && capture.mItems.empty())
                capture.mItems = std::move(kept.mItems);
        }
        Level &level = getLevelFor(player);
        const Vector3f position = player.getPosition();
        const Vector3f dropPosition(position.x, position.y + ITEM_DROP_HEIGHT, position.z);
        for (const ItemStack &item: capture.mItems)
            dropItem(level, dropPosition, item, ItemActorHandler::randomDropAroundMotion(),
                     ItemActorHandler::DEATH_DROP_PICKUP_DELAY, &player);
    }

    if (!keepExperience)
        _dropExperienceOnDeath(player, experience);
}

void ServerNetworkHandler::_dropExperienceOnDeath(ServerPlayer &player, int32_t experience) {
    // a sculk catalyst near took it already
    if (experience > 0 && !player.isDeathExperienceTaken())
        spawnExperienceOrbs(getLevelFor(player), player.getPosition(), experience);
    player.getExperience().reset();
    player.syncExperience();
    _sendAttributes(player);
}

void ServerNetworkHandler::_throwItem(ServerPlayer &player, const ItemStack &item) {
    if (item.isAir() || item.mCount <= 0)
        return;

    const Vector3f position = player.getPosition();
    const Vector3f dropPosition(position.x, position.y + ITEM_DROP_HEIGHT, position.z);

    const float yaw = player.getRotation().y * MathConstants::PI_F / 180.0f;
    const float pitch = player.getRotation().x * MathConstants::PI_F / 180.0f;

    const Vector3f motion(-std::sin(yaw) * std::cos(pitch) * THROW_SPEED, -std::sin(pitch) * THROW_SPEED + 0.1f,
                          std::cos(yaw) * std::cos(pitch) * THROW_SPEED);

    dropItem(getLevelFor(player), dropPosition, item, motion, THROW_PICKUP_DELAY, &player);
}

void ServerNetworkHandler::_dropInventoryOnDeath(ServerPlayer &player) {
    PlayerInventory &inventory = player.getInventory();
    Level &level = getLevelFor(player);
    const Vector3f position = player.getPosition();
    const Vector3f dropPosition(position.x, position.y + ITEM_DROP_HEIGHT, position.z);

    // everything is gathered first and dropped only once the inventory is cleared: dropping while extracting
    // would leave both the world copy and the saved copy on any interruption in between
    std::vector<ItemStack> toDrop;
    const auto dropOnDeath = [&](const ItemStack &item) {
        if (item.isAir() || item.mCount <= 0)
            return;
        if (ItemEnchantments::getLevel(item, EnchantmentIds::VANISHING) > 0)
            return;

        toDrop.push_back(item);
    };

    std::vector<std::pair<int, ItemStack>> keptItems;
    std::vector<std::pair<int, ItemStack>> keptArmor;
    for (int slot = 0; slot < PlayerInventory::CONTAINER_SIZE; slot++) {
        const ItemStack &item = inventory.getItem(slot);
        if (ItemProperties::keepsOnDeath(item))
            keptItems.emplace_back(slot, item);
        else
            dropOnDeath(item);
    }

    for (int slot = 0; slot < PlayerInventory::ARMOR_SIZE; slot++) {
        const ItemStack &item = inventory.getArmor(slot);
        if (ItemProperties::keepsOnDeath(item))
            keptArmor.emplace_back(slot, item);
        else
            dropOnDeath(item);
    }

    const ItemStack offhand = inventory.getOffhand();
    const bool keepOffhand = ItemProperties::keepsOnDeath(offhand);
    if (!keepOffhand)
        dropOnDeath(offhand);
    const ItemStack bodyArmor = inventory.getBodyArmor();
    const bool keepBodyArmor = ItemProperties::keepsOnDeath(bodyArmor);
    if (!keepBodyArmor)
        dropOnDeath(bodyArmor);
    dropOnDeath(inventory.getCursor());

    for (const ItemStack &item: TemporaryContainer::takeAll(inventory, TemporaryContainer::Scope::PlayerDied))
        dropOnDeath(item);

    inventory.clear();
    inventory.setSelectedSlot(0);

    for (auto &[slot, item]: keptItems)
        inventory.setItem(slot, std::move(item));
    for (auto &[slot, item]: keptArmor)
        inventory.setArmor(slot, std::move(item));
    if (keepOffhand)
        inventory.setOffhand(offhand);
    if (keepBodyArmor)
        inventory.setBodyArmor(bodyArmor);

    for (const ItemStack &item: toDrop)
        dropItem(level, dropPosition, item, ItemActorHandler::randomDropAroundMotion(),
                 ItemActorHandler::DEATH_DROP_PICKUP_DELAY, &player);

    _sendInventory(player);
}

Vector3f ServerNetworkHandler::_respawnPositionFor(ServerPlayer &player, Level *&destination,
                                                   std::optional<Vector3i> &anchor) {
    World &world = getWorldFor(player);
    Level &overworld = world.getOverworld();
    destination = &overworld;
    anchor.reset();
    if (!player.hasSpawnPoint() || player.getSpawnWorld() != world.getName())
        return overworld.getSpawnPositionForPlayer();

    // a spawn point in a turned-off Nether or End is kept for later but not used
    if (!world.hasLevel(player.getSpawnDimension()))
        return overworld.getSpawnPositionForPlayer();

    // a /spawnpoint spawn has no block to check
    if (!player.hasSpawnBlock()) {
        destination = &world.getLevel(player.getSpawnDimension());
        const Vector3i stand = player.getSpawnStandPosition();
        return Vector3f((float) stand.x + 0.5f, (float) stand.y, (float) stand.z + 0.5f);
    }

    if (player.getSpawnDimension() == DimensionType::Nether) {
        Level &nether = world.getLevel(DimensionType::Nether);
        const std::optional<Vector3f> respawn = RespawnAnchorBlock::findRespawnPosition(nether, player.getSpawnPoint(),
                                                                                        player.getSpawnStandPosition());
        if (respawn.has_value()) {
            destination = &nether;
            anchor = player.getSpawnPoint();
            return *respawn;
        }

        // the message follows the spawn dimension
        player.clearSpawnPoint();
        player.sendTranslation("§7%tile.respawn_anchor.notValid", {});
        return overworld.getSpawnPositionForPlayer();
    }

    const Vector3i bed = player.getSpawnPoint();
    const Vector3i &previous = player.getSpawnStandPosition();
    const Vector3f previousPosition((float) previous.x + 0.5f, (float) previous.y, (float) previous.z + 0.5f);
    Vector3i stand;
    if (!BedBlock::isValidAt(overworld, bed) || !BedBlock::findStandUpPosition(overworld, bed, previousPosition, stand)) {
        player.clearSpawnPoint();
        player.sendTranslation("§7%tile.bed.notValid", {});
        return overworld.getSpawnPositionForPlayer();
    }

    const bool onBed = BedBlock::matches(overworld.getBlockState(stand.x, stand.y, stand.z).mName);
    return Vector3f((float) stand.x + 0.5f, (float) stand.y + (onBed ? BED_HEIGHT : 0.0f), (float) stand.z + 0.5f);
}

namespace {
    // the client shrinks its own box when it dies, and can keep the small one. after the health: a client that still
    // counts itself dead would shrink it again
    void sendBodySize(ServerNetworkHandler &owner, ServerPlayer &player) {
        SetActorDataPacket packet;
        packet.mRuntimeActorId = (int64_t) player.getRuntimeId();
        packet.mTick = std::max<int64_t>(0, player.getMovementInputs().lastProcessedTick());
        EntityDataEntry entry;
        entry.mFormat = EntityDataFormat::Float;
        entry.mId = ActorFlags::WIDTH_DATA_ID;
        entry.mFloatValue = player.getBodyWidth();
        packet.mMetadata.mEntries.push_back(entry);
        entry.mId = ActorFlags::HEIGHT_DATA_ID;
        entry.mFloatValue = player.getPoseHeight();
        packet.mMetadata.mEntries.push_back(entry);
        owner.sendPacketTo(player.getNetworkIdentifier(), packet);
    }
}

void ServerNetworkHandler::_respawnPlayer(ServerPlayer &player) {
    if (!player.isDead())
        return;

    Level *destination = nullptr;
    std::optional<Vector3i> anchor;
    Vector3f spawn = _respawnPositionFor(player, destination, anchor);

    bool spawnChanged = false;
    EventSignal<PlayerRespawnBeforeEvent> &respawning = mEventBus.before().mPlayerRespawn;
    if (respawning.hasSubscribers()) {
        PlayerRespawnBeforeEvent event(player, spawn);
        respawning.emit(event);
        spawnChanged = event.mSpawnChanged;
        if (spawnChanged)
            spawn = event.mSpawn;
    }
    // a listener's position carries no dimension: it is an overworld one, and the anchor was not used
    if (spawnChanged) {
        destination = &getWorldFor(player).getOverworld();
        anchor.reset();
    }

    if (!player.isIn(*destination)) {
        const bool changed = changePlayerLevel(player, *destination, spawn, DimensionChangeCause::PlayerRespawn);
        const Vector3f &arrival = player.getPosition();
        if (!changed || !player.isIn(*destination) || arrival != spawn)
            anchor.reset();
        // a veto leaves the player at the death location; an accepted change may redirect the spawn
        spawn = arrival;
    }

    if (anchor.has_value())
        RespawnAnchorBlock::addCharge(*this, *destination, *anchor, -1);

    player.setDead(false);
    player.grantSpawnInvulnerability();
    player.resetHunger();
    player.setHealth(player.getMaxHealth());
    player.teleport(spawn);
    player.markTeleported();
    player.setRotation(Vector3f(0.0f, 0.0f, 0.0f));
    player.clearPendingMove();
    player.resetAirSupply();
    player.extinguish();

    // the other players still show the dead body, red and lying down: they get the player again, alive at the
    // spawn
    despawnPlayerForViewers(player);
    // on a cross-dimension respawn the spawn waits for the client's dimension ack like the player's own view
    if (!player.isAwaitingDimensionAck()) {
        for (auto &entry: mPlayers) {
            if (&entry.second != &player)
                spawnPlayerTo(entry.second, player);
        }
    }

    const Vector3f eyePosition(spawn.x, spawn.y + PLAYER_BASE_OFFSET, spawn.z);

    RespawnPacket respawn;
    respawn.mPosition = eyePosition;
    respawn.mState = RespawnPacket::State::ServerReady;
    respawn.mRuntimeActorId = player.getRuntimeId();
    mNetworkHandler->send(player.getNetworkIdentifier(), respawn, mCodecContext);

    MovePlayerPacket move;
    move.mRuntimeActorId = (int64_t) player.getRuntimeId();
    move.mPosition = eyePosition;
    move.mRotation = player.getRotation();
    move.mMode = MovePlayerMode::Respawn;
    move.mOnGround = true;
    mNetworkHandler->send(player.getNetworkIdentifier(), move, mCodecContext);

    _sendHealth(player);
    _sendEntityData(player);
    sendBodySize(*this, player);
    _sendAbilities(player);
    _sendInventory(player);
    ItemActorHandler::sendItemActorsTo(*this, player);
    sendActorsTo(player);
    _sendChunks(player);

    LOG_INFO(LogAreaID::Server, "%s respawned at %.2f %.2f %.2f", player.getName().c_str(), spawn.x, spawn.y, spawn.z);

    // world.afterEvents.playerSpawn fires on every respawn too, with initialSpawn false
    PlayerSpawnAfterEvent spawnEvent(player, false);
    mEventBus.after().mPlayerSpawn.emit(spawnEvent);
}
