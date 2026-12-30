#include "World/Item/MaceItem.h"

#include "World/Item/ItemClassRegistry.h"

FALCON_REGISTER_ITEM_CUSTOM(
        MaceItem, 30, [](const std::string &identifier) { return identifier == "minecraft:mace"; },
        [](const Item &item) -> std::unique_ptr<Item> { return std::make_unique<MaceItem>(item); });

#include "World/Actor/ServerActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Item/EnchantmentData.h"
#include "World/Item/ItemEnchantments.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/LevelEventPacket.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "Protocol/Types/ItemStack.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "World/Actor/Movement/PostImpulseFallDamageSystem.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Level.h"
#include "World/Level/WindBurst.h"
#include "Core/Event/Event.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace {
    const float SMASH_MINIMUM_FALL = 1.5f;
    const float SMASH_HEAVY_FALL = 5.0f;
    const float SMASH_PUSH_RADIUS = 2.5f;
    const float SMASH_PUSH_STRENGTH = 0.6f;
    const float SMASH_PUSH_LIFT = 0.6f;
    const char *const SMASH_CAUSE = "mace_smash";
    const float WIND_BURST_POWER = 3.0f;
    const char *WIND_BURST_PARTICLE = "minecraft:wind_explosion_emitter";

    // the launch of each level; the base game stops at three, commands go beyond
    float windBurstPush(int32_t level) {
        if (level <= 1)
            return 1.1f;
        if (level == 2)
            return 1.63f;
        return 2.06f + 0.35f * (float) (level - 3);
    }

    // the game measures from the eyes of a player, from the feet of a mob
    Vector3f originOf(const Actor &actor) {
        return actor.isPlayer() ? static_cast<const ServerPlayer &>(actor).getEyePosition() : actor.getPosition();
    }

    // a victim in the air raises none
    bool raisesDust(Level &level, const Actor &victim) {
        if (victim.isOnGround())
            return true;

        const Vector3f feet = victim.getPosition();
        const LiquidContact liquid = LiquidBlocksFetch::at(level, feet);
        if (liquid.water || liquid.lava)
            return true;

        const BlockState *state = level.peekBlockPtr((int32_t) std::floor(feet.x), (int32_t) std::floor(feet.y),
                                                     (int32_t) std::floor(feet.z));
        return state != nullptr && state->mName == BlockNames::POWDER_SNOW;
    }
}

MaceItem::MaceItem(const Item &base) : Item(base) {}

float MaceItem::computeSmashDamage(float fallDistance) {
    if (fallDistance <= SMASH_MINIMUM_FALL)
        return 0.0f;

    // 4 a block for the first three, 2 up to the eighth, 1 beyond
    if (fallDistance <= 3.0f)
        return 4.0f * fallDistance;
    if (fallDistance <= 8.0f)
        return 12.0f + 2.0f * (fallDistance - 3.0f);
    return 22.0f + (fallDistance - 8.0f);
}

float MaceItem::getAttackDamageBonus(const ItemStack &item, ServerPlayer &attacker) const {
    // the fall is client-reported: clamp before it drives damage
    const float fall = std::clamp(attacker.getFallDistance(), 0.0f, (float) MAX_SMASH_FALL);
    // rounded down as every enchantment bonus; density also counts a fall too short to smash
    const int32_t density = ItemEnchantments::getLevel(item, EnchantmentIds::DENSITY);
    return computeSmashDamage(fall) + std::floor(0.5f * (float) density * fall);
}

const char *MaceItem::getAttackCause(const ServerPlayer &attacker) const {
    return attacker.getFallDistance() > SMASH_MINIMUM_FALL ? SMASH_CAUSE : nullptr;
}

float MaceItem::getArmorEfficiency(const ItemStack &item) const {
    const int32_t breach = ItemEnchantments::getLevel(item, EnchantmentIds::BREACH);
    if (breach <= 0)
        return 1.0f;

    return (float) (100 - breach * 15) / 100.0f;
}

void MaceItem::onPostAttack(ServerNetworkHandler &owner, ServerPlayer &attacker, Actor &victim, float damage,
                            const ItemStack &item) const {
    (void) damage;
    if (attacker.getFallDistance() <= SMASH_MINIMUM_FALL)
        return;

    if (!attacker.getFlags().get(ActorFlag::Gliding))
        smash(owner, attacker, victim);

    const int32_t windBurst = ItemEnchantments::getLevel(item, EnchantmentIds::WIND_BURST);
    if (windBurst > 0)
        applyWindBurst(owner, attacker, windBurst);
}

void MaceItem::smash(ServerNetworkHandler &owner, ServerPlayer &attacker, Actor &victim) {
    const Vector3f position = attacker.getPosition();
    Level &world = owner.getLevelFor(attacker);
    const char *sound = !victim.isOnGround()                             ? LevelSoundEvent::MACE_SMASH_AIR
                        : attacker.getFallDistance() > SMASH_HEAVY_FALL ? LevelSoundEvent::MACE_HEAVY_SMASH_GROUND
                                                                         : LevelSoundEvent::MACE_SMASH_GROUND;
    owner.playLevelSound(world, sound, position);
    if (raisesDust(world, victim))
        owner.broadcastLevelEvent(world, LevelEventPacket::Event::ParticleSmashAttackGroundDust, victim.getPosition(),
                                  0);

    // the blow stops the attacker in the air: its landing counts from here
    Vector3f motion = attacker.getVelocityToPush();
    motion.y = 0.0f;
    attacker.applyServerMotion(owner, motion);
    PostImpulseFallDamageSystem::startAtLowest(attacker);

    pushNearby(owner, attacker, victim);
}

void MaceItem::pushNearby(ServerNetworkHandler &owner, const ServerPlayer &attacker, const Actor &victim) {
    const AxisAlignedBB area = ActorPushSystem::boundingBoxOf(victim).expand(SMASH_PUSH_RADIUS, SMASH_PUSH_RADIUS,
                                                                             SMASH_PUSH_RADIUS);
    const Vector3f center = originOf(victim);
    const auto isNear = [&](const Actor &target) {
        return &target != &victim && target.sharesLevelWith(victim)
               && ActorPushSystem::boundingBoxOf(target).intersectsWith(area);
    };
    const auto pushed = [&](const Actor &target, const Vector3f &motion) {
        const Vector3f at = originOf(target);
        const Vector3f away(at.x - center.x, at.y - center.y, at.z - center.z);
        const float distance = std::sqrt(away.x * away.x + away.y * away.y + away.z * away.z);
        const float share = distance < 0.0001f ? 0.0f
                                               : (SMASH_PUSH_RADIUS - distance) * SMASH_PUSH_STRENGTH / distance;
        return Vector3f(motion.x + away.x * share, motion.y + SMASH_PUSH_LIFT, motion.z + away.z * share);
    };

    for (auto &entry: owner.getActorMap()) {
        auto *mob = dynamic_cast<MobActor *>(entry.second.get());
        if (mob == nullptr || !mob->isAlive() || mob->isOwnedBy(attacker) || !isNear(*mob))
            continue;

        mob->setMotion(pushed(*mob, mob->getMotion()));
        owner.sendActorMotion(*mob);
    }

    for (auto &entry: owner.getPlayers()) {
        ServerPlayer &player = entry.second;
        if (&player == &attacker || !player.isSpawned() || player.isDead() || player.isSpectator() || !isNear(player))
            continue;

        player.applyServerMotion(owner, pushed(player, player.getVelocityToPush()));
    }
}

void MaceItem::applyWindBurst(ServerNetworkHandler &owner, ServerPlayer &attacker, int32_t level) {
    // unlike the smash and a wind charge, the launch spares no landing: only the next hit does
    PostImpulseFallDamageSystem::stop(attacker);
    // the fall that led to the hit is spent: the client can touch the ground before the launch reaches it
    attacker.resetFallDistance();

    WindBurst::Settings settings;
    settings.mPower = WIND_BURST_POWER;
    settings.mKnockbackScaling = windBurstPush(level);
    settings.mTogglesBlocks = true;
    settings.mAllowUnderwater = true;

    Level &world = owner.getLevelFor(attacker);
    const Vector3f center = attacker.getPosition();
    WindBurst::burst(owner, world, center, settings, nullptr);
    owner.spawnParticleEffect(world, WIND_BURST_PARTICLE, center);
    owner.playLevelSound(world, LevelSoundEvent::WIND_CHARGE_BURST, center);
}
