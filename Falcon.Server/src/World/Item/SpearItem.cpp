#include "World/Item/SpearItem.h"

#include "World/Item/ItemClassRegistry.h"

FALCON_REGISTER_ITEM(SpearItem, 80);

#include "World/Actor/ActorClassRegistry.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Actor/ServerActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "Core/Math/MathConstants.h"
#include "World/Item/EnchantmentData.h"
#include "World/Item/ItemEnchantments.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "Protocol/Types/ItemDefinition.h"
#include "Protocol/Types/StartGameTypes.h"
#include "World/Actor/Movement/MovementConstants.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace {
    const float MINIMUM_SPEED = 0.13f;
    const float MINIMUM_LUNGE_FOOD = 6.0f;
    const int32_t SWEEP_INTERVAL_TICKS = 5;
    const float MAX_STAB_DISTANCE = 5.0f;
    const float MINIMUM_AIM_DOT = 0.866f;
    const float SWEEP_REACH = 1.5f;
    const float SWEEP_EXPAND_HORIZONTAL = 1.5f;
    const float SWEEP_EXPAND_VERTICAL = 1.0f;
    using MovementPhysics::PLAYER_EYE_HEIGHT;
    const float PLAYER_WIDTH = 0.6f;
    const float PLAYER_HEIGHT = 1.8f;

    float eyeHeightOf(float height) {
        return std::min(height * 0.5f + 0.1f, height);
    }

    const float BASE_MOVEMENT_SPEED = 0.1f;
    const float SPRINT_SPEED_MULTIPLIER = 1.3f;

    float movementSpeedOf(const ServerPlayer &player) {
        float speed = BASE_MOVEMENT_SPEED * player.getMovementSpeedMultiplier();
        if (player.getFlags().get(ActorFlag::Sprinting))
            speed *= SPRINT_SPEED_MULTIPLIER;
        return speed;
    }

    // the game's kinetic_weapon damage conditions per tier: the charge hurts only after its delay, for a limited
    // time, and only an entity the holder closes in on at 4.6 blocks a second or more
    const float MIN_RELATIVE_SPEED = 4.6f;
    const float TICKS_PER_SECOND = 20.0f;

    struct ChargeTiming {
        const char *mIdentifier;
        int32_t mDelayTicks;
        int32_t mDamageTicks;
    };

    const ChargeTiming CHARGE_TIMINGS[] = {{"minecraft:wooden_spear", 15, 300},  {"minecraft:stone_spear", 14, 275},
                                           {"minecraft:copper_spear", 13, 250},  {"minecraft:iron_spear", 12, 225},
                                           {"minecraft:golden_spear", 14, 275},  {"minecraft:diamond_spear", 10, 200},
                                           {"minecraft:netherite_spear", 8, 175}};

    const ChargeTiming *chargeTimingOf(const std::string &identifier) {
        for (const ChargeTiming &timing: CHARGE_TIMINGS) {
            if (identifier == timing.mIdentifier)
                return &timing;
        }
        return nullptr;
    }

    std::string tierNameOf(const std::string &identifier) {
        const size_t colon = identifier.find(':');
        return colon == std::string::npos ? identifier : identifier.substr(colon + 1);
    }
}

SpearItem::SpearItem(const Item &base) : Item(base), mTierName(tierNameOf(base.getIdentifier())) {}

bool SpearItem::matches(const std::string &identifier) {
    static const std::string suffix = "_spear";
    return identifier.size() > suffix.size()
           && identifier.compare(identifier.size() - suffix.size(), suffix.size(), suffix) == 0;
}

float SpearItem::getKineticDamage(float speed) const {
    return (float) getAttackDamage() * 1.5f + speed * 3.0f;
}

float SpearItem::getJabDamage(const ItemStack &item) const {
    const int32_t lungeLevel = ItemEnchantments::getLevel(item, EnchantmentIds::LUNGE);
    return (float) getAttackDamage() + (float) lungeLevel * 1.5f;
}

Actor *SpearItem::findTarget(ServerNetworkHandler &owner, ServerPlayer &player, float maxDistance) const {
    const Vector3f playerPosition = player.getPosition();
    const Vector3f eyePosition(playerPosition.x, playerPosition.y + PLAYER_EYE_HEIGHT, playerPosition.z);
    const Vector3f direction = player.getLookDirection();

    Actor *best = nullptr;
    float bestScore = -1.0f;

    const auto consider = [&](Actor &candidate, float width, float height) {
        (void) width;
        if (!candidate.sharesLevelWith(player))
            return;

        const Vector3f candidatePosition = candidate.getPosition();
        const Vector3f target(candidatePosition.x, candidatePosition.y + eyeHeightOf(height) * 0.5f,
                              candidatePosition.z);

        const float dx = target.x - eyePosition.x;
        const float dy = target.y - eyePosition.y;
        const float dz = target.z - eyePosition.z;
        const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (distance <= 0.0f || distance > maxDistance)
            return;

        const float dot = (direction.x * dx + direction.y * dy + direction.z * dz) / distance;
        if (dot < MINIMUM_AIM_DOT)
            return;

        const float score = dot - (distance / maxDistance) * 0.1f;
        if (score <= bestScore)
            return;

        bestScore = score;
        best = &candidate;
    };

    for (auto &entry: owner.getActorMap()) {
        ServerActor &candidate = *entry.second;
        if (!candidate.isAlive() || candidate.isDead() || candidate.isProjectile())
            continue;

        const ActorSize size = candidate.getSize();
        consider(candidate, size.mWidth, size.mHeight);
    }

    for (auto &entry: owner.getPlayers()) {
        ServerPlayer &candidate = entry.second;
        if (&candidate == &player || !candidate.isSpawned() || candidate.isDead())
            continue;
        if (candidate.isCreative()
            || candidate.isSpectator())
            continue;
        if (!owner.getWorldFor(candidate).getOverworld().getGameRules().getBool("pvp"))
            continue;

        consider(candidate, PLAYER_WIDTH, PLAYER_HEIGHT);
    }

    return best;
}

float SpearItem::closingSpeedOf(ServerNetworkHandler &owner, const ServerPlayer &player, const Actor &target) const {
    // a rider charges at its mount's speed
    const ServerActor *vehicle = player.isRiding() ? owner.getActor(player.getVehicleId()) : nullptr;
    const Vector3f holder = vehicle != nullptr               ? vehicle->getMotion()
                            : player.hasSimulatedVelocity() ? player.getSimulatedVelocity()
                                                            : player.getMotion();
    const Vector3f other = target.getMotion();
    const Vector3f direction = player.getLookDirection();
    return ((holder.x - other.x) * direction.x + (holder.y - other.y) * direction.y
            + (holder.z - other.z) * direction.z)
           * TICKS_PER_SECOND;
}

Actor *SpearItem::findSweepTarget(ServerNetworkHandler &owner, ServerPlayer &player) const {
    const Vector3f direction = player.getLookDirection();
    const Vector3f playerPosition = player.getPosition();

    const float minX = playerPosition.x - PLAYER_WIDTH * 0.5f - SWEEP_EXPAND_HORIZONTAL + direction.x * SWEEP_REACH;
    const float maxX = playerPosition.x + PLAYER_WIDTH * 0.5f + SWEEP_EXPAND_HORIZONTAL + direction.x * SWEEP_REACH;
    const float minY = playerPosition.y - SWEEP_EXPAND_VERTICAL + direction.y * SWEEP_REACH;
    const float maxY = playerPosition.y + PLAYER_HEIGHT + SWEEP_EXPAND_VERTICAL + direction.y * SWEEP_REACH;
    const float minZ = playerPosition.z - PLAYER_WIDTH * 0.5f - SWEEP_EXPAND_HORIZONTAL + direction.z * SWEEP_REACH;
    const float maxZ = playerPosition.z + PLAYER_WIDTH * 0.5f + SWEEP_EXPAND_HORIZONTAL + direction.z * SWEEP_REACH;

    Actor *best = nullptr;
    float closestDistance = std::numeric_limits<float>::max();

    const auto consider = [&](Actor &candidate, float width, float height) {
        if (!candidate.sharesLevelWith(player))
            return;

        const Vector3f candidatePosition = candidate.getPosition();
        const float half = width * 0.5f;
        if (candidatePosition.x + half < minX || candidatePosition.x - half > maxX)
            return;
        if (candidatePosition.y + height < minY || candidatePosition.y > maxY)
            return;
        if (candidatePosition.z + half < minZ || candidatePosition.z - half > maxZ)
            return;

        const float dx = candidatePosition.x - playerPosition.x;
        const float dy = candidatePosition.y - playerPosition.y;
        const float dz = candidatePosition.z - playerPosition.z;
        const float distance = dx * dx + dy * dy + dz * dz;
        if (distance >= closestDistance)
            return;

        closestDistance = distance;
        best = &candidate;
    };

    for (auto &entry: owner.getActorMap()) {
        ServerActor &candidate = *entry.second;
        if (!candidate.isAlive() || candidate.isDead() || candidate.isProjectile())
            continue;

        const ActorSize size = candidate.getSize();
        consider(candidate, size.mWidth, size.mHeight);
    }

    for (auto &entry: owner.getPlayers()) {
        ServerPlayer &candidate = entry.second;
        if (&candidate == &player || !candidate.isSpawned() || candidate.isDead())
            continue;
        if (candidate.isCreative()
            || candidate.isSpectator())
            continue;
        if (!owner.getWorldFor(candidate).getOverworld().getGameRules().getBool("pvp"))
            continue;

        consider(candidate, PLAYER_WIDTH, PLAYER_HEIGHT);
    }

    return best;
}

void SpearItem::applySpearDamage(ServerNetworkHandler &owner, ServerPlayer &attacker, Actor &target,
                                 float damage) const {
    bool hurt = false;
    if (ServerPlayer *victim = dynamic_cast<ServerPlayer *>(&target)) {
        const DamageResult result =
                owner.hurt(*victim, damage,
                           ActorDamageSource::attack("death.attack.player", victim->getName(), attacker,
                                                     attacker.getName(), attacker.getPosition()));
        hurt = result == DamageResult::Dealt || result == DamageResult::Absorbed;
    } else if (ServerActor *actor = dynamic_cast<ServerActor *>(&target)) {
        hurt = owner.damageActor(*actor, damage,
                                 ActorDamageSource::attack("death.attack.player", actor->getName(), attacker,
                                                           attacker.getName(), attacker.getPosition()));
    }
    if (hurt)
        attacker.exhaust(attacker.getExhaustionCosts().mAttack);
}

bool SpearItem::getLungeImpulse(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                                Vector3f &impulse) const {
    const int32_t lungeLevel = ItemEnchantments::getLevel(item, EnchantmentIds::LUNGE);
    if (lungeLevel <= 0)
        return false;

    if (player.getFlags().get(ActorFlag::Swimming) || player.getFlags().get(ActorFlag::Gliding))
        return false;

    if (LiquidBlocksFetch::at(owner.getLevelFor(player), player.getPosition()).water)
        return false;

    const int32_t gameType = player.getGameType();
    const bool finiteResources = gameType == (int32_t) GameType::Survival || gameType == (int32_t) GameType::Adventure;
    if (finiteResources && player.getFood() < MINIMUM_LUNGE_FOOD)
        return false;

    const Vector3f direction = player.getLookDirection();
    const float length = std::sqrt(direction.x * direction.x + direction.z * direction.z);
    if (length <= 0.0f)
        return false;

    const float push = 0.5f + (float) lungeLevel * 0.4f;
    impulse = Vector3f((direction.x / length) * push, 0.0f, (direction.z / length) * push);
    return true;
}

void SpearItem::applyLunge(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item) const {
    Vector3f impulse;
    if (!getLungeImpulse(owner, player, item, impulse))
        return;

    Vector3f motion = player.hasSimulatedVelocity() ? player.getSimulatedVelocity() : player.getMotion();
    motion.x += impulse.x;
    motion.z += impulse.z;
    player.applyServerMotion(owner, motion);

    const int32_t lungeLevel = ItemEnchantments::getLevel(item, EnchantmentIds::LUNGE);

    const char *sound = lungeLevel >= 3 ? LevelSoundEvent::LUNGE_3
                                        : (lungeLevel == 2 ? LevelSoundEvent::LUNGE_2 : LevelSoundEvent::LUNGE_1);
    owner.playLevelSound(owner.getLevelFor(player), sound, player.getPosition(), "minecraft:player");

    player.exhaust(player.getExhaustionCosts().mLunge * (float) lungeLevel);
}

bool SpearItem::onStartUsing(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item) const {
    (void) item;
    owner.playLevelSound(owner.getLevelFor(player), "item." + mTierName + ".use", player.getPosition(),
                         "minecraft:player");

    // staying in the using state drives the sweep in onUsingTick
    return true;
}

// the jab, standing or running; Lunge goes with it
bool SpearItem::onUseAsAttack(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item) const {
    if (player.hasItemCooldown(item, owner.getCurrentTick()))
        return true;

    player.startItemCooldown(item, owner.getCurrentTick());
    applyLunge(owner, player, item);

    Level &level = owner.getLevelFor(player);
    Actor *target = findTarget(owner, player, MAX_STAB_DISTANCE);
    if (target != nullptr) {
        applySpearDamage(owner, player, *target, getJabDamage(item));
        owner.playLevelSound(level, "item." + mTierName + ".attack_hit", player.getPosition(), "minecraft:player");
    } else {
        owner.playLevelSound(level, "item." + mTierName + ".attack_miss", player.getPosition(), "minecraft:player");
    }

    owner.damagePlayerHeldItem(player, 1);
    return true;
}

void SpearItem::onUsingTick(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                            int32_t elapsedTicks) const {
    const ChargeTiming *timing = chargeTimingOf(getIdentifier());
    if (timing == nullptr || elapsedTicks < timing->mDelayTicks
        || elapsedTicks > timing->mDelayTicks + timing->mDamageTicks)
        return;
    if ((elapsedTicks - timing->mDelayTicks) % SWEEP_INTERVAL_TICKS != 0)
        return;

    const float speed = movementSpeedOf(player);
    if (speed < MINIMUM_SPEED)
        return;

    Actor *target = findSweepTarget(owner, player);
    if (target == nullptr || closingSpeedOf(owner, player, *target) < MIN_RELATIVE_SPEED)
        return;

    applySpearDamage(owner, player, *target, getKineticDamage(speed));
    owner.playLevelSound(owner.getLevelFor(player), "item." + mTierName + ".attack_hit", player.getPosition(),
                         "minecraft:player");
}

bool SpearItem::onStopUsing(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                            int32_t elapsedTicks) const {
    (void) owner;
    (void) player;
    (void) item;
    (void) elapsedTicks;

    // releasing only ends the sweep
    return true;
}
