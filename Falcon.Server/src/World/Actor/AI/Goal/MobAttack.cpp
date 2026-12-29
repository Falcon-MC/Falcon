#include "World/Actor/AI/Goal/MobAttack.h"

#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "Network/ServerNetworkHandler.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "World/Actor/MobEffect.h"
#include "World/Item/EnchantmentData.h"
#include "World/Item/ItemData.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Level/Level.h"

#include <algorithm>

namespace {
    const char *const DEATH_MESSAGE = "death.attack.mob";
    const char *const ATTACK_COMPONENT = "minecraft:attack";
    const float TICKS_PER_SECOND = 20.0f;
    const float KNOCKBACK_PER_ENCHANTMENT_LEVEL = 1.15f;

    // the vanilla table counts the 1 of an empty hand, which a mob does not have
    float weaponDamage(const ItemStack &weapon) {
        if (weapon.isAir() || weapon.mDefinition == nullptr)
            return 0.0f;

        const std::string &identifier = weapon.mDefinition->getIdentifier();
        const ItemData *data = ItemDataTable::find(identifier);
        if (data != nullptr)
            return data->mAttackDamage > 0 ? (float) (data->mAttackDamage - 1) : 0.0f;
        const CustomItemDefinition *custom = CustomContentRegistry::getInstance().findItem(identifier);
        return custom == nullptr ? 0.0f : (float) custom->mDamage;
    }
}

float MobAttack::damageOf(ServerNetworkHandler &owner, const MobActor &mob, const Actor &target) {
    const float damage = mob.getAttackDamage();
    if (damage <= 0.0f)
        return 0.0f;

    const ItemStack &weapon = mob.getEquipment().getSlot(MobEquipment::MAINHAND);
    const float enchantmentDamage = target.getMeleeEnchantmentBonus(owner.getLevelFor(target), weapon);
    return mob.applyAttackEffects(damage + weaponDamage(weapon) + enchantmentDamage);
}

bool MobAttack::hit(ServerNetworkHandler &owner, MobActor &mob, Actor &target, float damage, bool knocksBack) {
    if (damage <= 0.0f)
        return false;

    const ItemStack weapon = mob.getEquipment().getSlot(MobEquipment::MAINHAND);
    ActorDamageSource source = ActorDamageSource::attack(DEATH_MESSAGE, target.getName(), mob, mob.getName(),
                                                         mob.getPosition());
    source.withKnockbackLevel(KNOCKBACK_PER_ENCHANTMENT_LEVEL
                                      * (float) ItemEnchantments::getLevel(weapon, EnchantmentIds::KNOCKBACK)
                              + (mob.getFlags().get(ActorFlag::Sprinting) ? 1.0f : 0.0f));
    if (!knocksBack)
        source.withoutKnockback();

    bool landed = false;
    if (ServerPlayer *player = dynamic_cast<ServerPlayer *>(&target)) {
        const DamageResult result = owner.hurt(*player, damage, source);
        if (result == DamageResult::Blocked) {
            mob.onAttackBlocked(owner, *player);
            return false;
        }
        landed = result == DamageResult::Dealt || result == DamageResult::Absorbed;
    } else if (ServerActor *actor = dynamic_cast<ServerActor *>(&target)) {
        landed = owner.damageActor(*actor, damage, source);
    }

    if (!landed)
        return false;

    if (target.isAlive() && !target.isDead()) {
        const bool wasOnFire = target.isOnFire();
        target.onMeleeEnchantmentHit(weapon, owner, mob);
        if (auto *player = dynamic_cast<ServerPlayer *>(&target); player != nullptr && !wasOnFire && player->isOnFire())
            owner._sendEntityData(*player);
    }
    MobAnger::restart(mob);
    applyAttackEffect(owner, mob, target);
    return true;
}

bool MobAttack::isTouching(const MobActor &mob, const Actor &target, float reach) {
    const AxisAlignedBB reachBox = ActorPushSystem::boundingBoxOf(mob).expand(reach, reach, reach);
    return reachBox.intersectsWith(ActorPushSystem::boundingBoxOf(target));
}

bool MobAttack::attackEffect(const MobActor &mob, MobEffectInstance &effect) {
    // effect_name, effect_duration in seconds and effect_amplifier defaulting to 0
    const json::Value *attack = mob.getComponent(ATTACK_COMPONENT);
    const json::Value *name = attack == nullptr ? nullptr : attack->get("effect_name");
    if (name == nullptr || !parseDefinitionMobEffect(name->string(), effect.mId))
        return false;

    const json::Value *duration = attack->get("effect_duration");
    const json::Value *amplifier = attack->get("effect_amplifier");
    // truncated to ticks, never below 0
    effect.mDuration = duration == nullptr ? 0
                                           : std::max(0, (int32_t) ((float) duration->number(0.0) * TICKS_PER_SECOND));
    effect.mAmplifier = amplifier == nullptr ? 0 : amplifier->integer(0);
    // the easy cave spider poison group sets a zero duration: no ailment at all
    return effect.mDuration > 0;
}

void MobAttack::applyAttackEffect(ServerNetworkHandler &owner, const MobActor &mob, Actor &target) {
    // a fatal hit already cleared the victim's effects: one added now would survive the respawn
    if (!target.isAlive() || target.isDead())
        return;

    MobEffectInstance effect;
    if (attackEffect(mob, effect))
        owner.addEffect(target, effect.mId, effect.mAmplifier, effect.mDuration);
}
