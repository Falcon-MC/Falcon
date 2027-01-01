#include "World/Actor/MobEffect.h"

#include "Core/NBT/Tag.h"
#include "World/Actor/Actor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Mob/Hostile/EnderDragon.h"
#include "World/Actor/Mob/Hostile/SilverfishActor.h"
#include "World/Actor/Mob/Hostile/SlimeActor.h"
#include "World/Item/ItemData.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/Components/PlacementOrientation.h"
#include "World/Level/Block/PlacementHelpers.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/Block/Systems/RandomTickSystem.h"
#include "World/Level/Level.h"
#include "World/Level/WindBurst.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "Protocol/Types/StartGameTypes.h"
#include "Core/Event/EventBus.h"
#include "Core/Math/MathConstants.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <limits>
#include <vector>

namespace {
    constexpr const char *HEALTH = "minecraft:health";
    constexpr const char *MOVEMENT = "minecraft:movement";
    constexpr const char *ABSORPTION = "minecraft:absorption";

    std::string lower(std::string value) {
        for (char &c: value)
            c = (char) std::tolower((unsigned char) c);
        return value;
    }

    Vector3f bodyCenter(const Actor &actor) {
        Vector3f center = actor.getPosition();
        if (const auto *player = dynamic_cast<const ServerPlayer *>(&actor))
            center.y += player->getBodyHeight() * 0.5f;
        else if (const auto *entity = dynamic_cast<const ServerActor *>(&actor))
            center.y += entity->getSize().mHeight * 0.5f;
        return center;
    }

    void applyEffectDamage(Actor &actor, float amount, ServerNetworkHandler *owner) {
        if (!actor.isAlive())
            return;
        amount = actor.resistDamage(amount);
        actor.reduceHealth(amount);
        if (owner != nullptr && amount > 0.0f)
            InfestedMobEffect::onHurt(*owner, actor);
    }
}

const char *getMobEffectName(MobEffectId id) {
    switch (id) {
        case MobEffectId::Speed:
            return "speed";
        case MobEffectId::Slowness:
            return "slowness";
        case MobEffectId::Haste:
            return "haste";
        case MobEffectId::MiningFatigue:
            return "mining_fatigue";
        case MobEffectId::Strength:
            return "strength";
        case MobEffectId::InstantHealth:
            return "instant_health";
        case MobEffectId::InstantDamage:
            return "instant_damage";
        case MobEffectId::JumpBoost:
            return "jump_boost";
        case MobEffectId::Nausea:
            return "nausea";
        case MobEffectId::Regeneration:
            return "regeneration";
        case MobEffectId::Resistance:
            return "resistance";
        case MobEffectId::FireResistance:
            return "fire_resistance";
        case MobEffectId::WaterBreathing:
            return "water_breathing";
        case MobEffectId::Invisibility:
            return "invisibility";
        case MobEffectId::Blindness:
            return "blindness";
        case MobEffectId::NightVision:
            return "night_vision";
        case MobEffectId::Hunger:
            return "hunger";
        case MobEffectId::Weakness:
            return "weakness";
        case MobEffectId::Poison:
            return "poison";
        case MobEffectId::Wither:
            return "wither";
        case MobEffectId::HealthBoost:
            return "health_boost";
        case MobEffectId::Absorption:
            return "absorption";
        case MobEffectId::Saturation:
            return "saturation";
        case MobEffectId::Levitation:
            return "levitation";
        case MobEffectId::FatalPoison:
            return "fatal_poison";
        case MobEffectId::ConduitPower:
            return "conduit_power";
        case MobEffectId::SlowFalling:
            return "slow_falling";
        case MobEffectId::BadOmen:
            return "bad_omen";
        case MobEffectId::VillageHero:
            return "village_hero";
        case MobEffectId::Darkness:
            return "darkness";
        case MobEffectId::TrialOmen:
            return "trial_omen";
        case MobEffectId::WindCharged:
            return "wind_charged";
        case MobEffectId::Weaving:
            return "weaving";
        case MobEffectId::Oozing:
            return "oozing";
        case MobEffectId::Infested:
            return "infested";
        case MobEffectId::RaidOmen:
            return "raid_omen";
        case MobEffectId::Freezing:
            return "freezing";
    }
    return "unknown";
}

bool isKnownMobEffect(int32_t raw) {
    return raw >= 1 && raw <= MAX_MOB_EFFECT_ID && std::string(getMobEffectName((MobEffectId) raw)) != "unknown";
}

bool parseMobEffect(const std::string &value, MobEffectId &id) {
    std::string key = lower(value);
    if (key.rfind("minecraft:", 0) == 0)
        key.erase(0, 10);
    for (int32_t raw = 1; raw <= MAX_MOB_EFFECT_ID; raw++) {
        MobEffectId candidate = (MobEffectId) raw;
        if (isKnownMobEffect(raw) && key == getMobEffectName(candidate)) {
            id = candidate;
            return true;
        }
    }
    try {
        size_t consumed = 0;
        int raw = std::stoi(key, &consumed);
        if (consumed == key.size() && isKnownMobEffect(raw)) {
            id = (MobEffectId) raw;
            return true;
        }
    } catch (...) {
    }
    return false;
}

bool parseDefinitionMobEffect(const std::string &value, MobEffectId &id) {
    const std::string key = lower(value);
    if (key == "heal") {
        id = MobEffectId::InstantHealth;
        return true;
    }
    if (key == "harm") {
        id = MobEffectId::InstantDamage;
        return true;
    }
    return parseMobEffect(key, id);
}

void AbsorptionMobEffect::onAdd(Actor &actor, const MobEffectInstance &instance) const {
    actor.getAttributes().setClamped(ABSORPTION, 4.0f * (float) instance.level());
}

void AbsorptionMobEffect::onRemove(Actor &actor, const MobEffectInstance &) const {
    actor.getAttributes().setClamped(ABSORPTION, 0.0f);
}

void HealthBoostMobEffect::onAdd(Actor &actor, const MobEffectInstance &instance) const {
    // only the maximum: the new hearts start empty
    actor.getAttributes().addMaximum(HEALTH, 4.0f * (float) instance.level());
}

void HealthBoostMobEffect::onRemove(Actor &actor, const MobEffectInstance &instance) const {
    actor.getAttributes().addMaximum(HEALTH, -4.0f * (float) instance.level());
    actor.getAttributes().setClamped(HEALTH, actor.getHealth());
}

// the maximum moves once: a refresh costs none of the boosted hearts
void HealthBoostMobEffect::onRefresh(Actor &actor, const MobEffectInstance &previous,
                                     const MobEffectInstance &instance) const {
    actor.getAttributes().addMaximum(HEALTH, 4.0f * (float) (instance.level() - previous.level()));
    actor.getAttributes().setClamped(HEALTH, actor.getHealth());
}

void HungerMobEffect::tick(Actor &actor, const MobEffectInstance &instance, ServerNetworkHandler *) const {
    actor.exhaust(0.005f * (float) instance.level());
}

void InstantHealthMobEffect::tick(Actor &actor, const MobEffectInstance &instance, ServerNetworkHandler *) const {
    actor.heal((float) (4 << std::min(instance.mAmplifier, 7)));
}

void InstantDamageMobEffect::tick(Actor &actor, const MobEffectInstance &instance, ServerNetworkHandler *owner) const {
    applyEffectDamage(actor, (float) (6 << std::min(instance.mAmplifier, 7)), owner);
}

void WeavingMobEffect::onDeath(Level &level, const Actor &actor) {
    if (!actor.isPlayer() && !level.getGameRules().getBool("mobgriefing"))
        return;

    const Vector3f feet = actor.getPosition();
    const Vector3i center((int32_t) std::floor(feet.x), (int32_t) std::floor(feet.y),
                          (int32_t) std::floor(feet.z));
    std::array<Vector3i, 27> candidates;
    int count = 0;
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            for (int dz = -1; dz <= 1; ++dz)
                candidates[count++] = Vector3i(center.x + dx, center.y + dy, center.z + dz);
        }
    }

    static const BlockState web(BlockNames::WEB);
    int remaining = 2 + RandomTickSystem::nextInt(2);
    while (count > 0 && remaining > 0) {
        const int index = RandomTickSystem::nextInt(count);
        const Vector3i at = candidates[index];
        candidates[index] = candidates[--count];
        if (at.y <= level.getMinY() || at.y > level.getMaxY() || level.isSpawnProtected(at))
            continue;

        const BlockState *target = level.peekBlockPtr(at.x, at.y, at.z);
        if (!target || target->mName != BlockNames::AIR)
            continue;
        const BlockState *extra = level.peekBlockPtr(at.x, at.y, at.z, 1);
        if (extra && extra->mName != BlockNames::AIR)
            continue;
        const BlockState *below = level.peekBlockPtr(at.x, at.y - 1, at.z);
        if (!below || !PlacementHelpers::hasSolidFace(*below, PlacementOrientation::FACE_UP))
            continue;
        if (BlockChangeSystem::change(level, at, web, BlockChangeCause::Form, true))
            --remaining;
    }
}

void InfestedMobEffect::onHurt(ServerNetworkHandler &owner, const Actor &actor) {
    if (!actor.hasEffect(MobEffectId::Infested) || RandomTickSystem::nextFloat() > 0.1f)
        return;

    Level &level = owner.getLevelFor(actor);
    const Vector3f center = bodyCenter(actor);
    const Vector3f rotation = actor.getRotation();
    const float pitch = rotation.x * MathConstants::DEGREES_TO_RADIANS_F;
    const float yaw = rotation.y * MathConstants::DEGREES_TO_RADIANS_F;
    const float kick = 0.3f * std::cos(pitch);

    const int count = 1 + RandomTickSystem::nextInt(2);
    for (int i = 0; i < count; ++i) {
        const float direction = yaw + (RandomTickSystem::nextFloat() - 0.5f) * MathConstants::PI_F;
        const Vector3f motion(-std::sin(direction) * kick, -std::sin(pitch) * 0.45f,
                              std::cos(direction) * kick);
        const float spawnYaw = RandomTickSystem::nextFloat() * 360.0f;
        const Vector3f spawnRotation(rotation.x, spawnYaw, spawnYaw);
        if (owner.spawnActor(level, SilverfishActor::IDENTIFIER, center, [spawnRotation, motion](ServerActor &silverfish) {
                silverfish.setRotation(spawnRotation);
                silverfish.setMotion(motion);
            }))
            owner.playLevelSound(level, "hurt", center, SilverfishActor::IDENTIFIER);
    }
}

void OozingMobEffect::onDeath(ServerNetworkHandler &owner, Level &level, const Actor &actor) {
    Vector3f position = actor.getPosition();
    position.y += 0.5f;
    const float pitch = actor.getRotation().x;
    for (int i = 0; i < 2; ++i) {
        const float yaw = RandomTickSystem::nextFloat() * 360.0f;
        owner.spawnActor(level, SlimeActor::IDENTIFIER, position, [pitch, yaw](ServerActor &slime) {
            static_cast<SlimeActor &>(slime).setSizeVariant(AbstractSlimeActor::MEDIUM_SIZE);
            slime.setRotation(Vector3f(pitch, yaw, yaw));
        });
    }
}

void WindChargedMobEffect::onDeath(ServerNetworkHandler &owner, Level &level, const Actor &actor) {
    WindBurst::Settings settings;
    settings.mPower = 3.0f + 2.0f * RandomTickSystem::nextFloat();
    settings.mMaxResistance = std::numeric_limits<float>::max();
    settings.mTogglesBlocks = true;
    settings.mAllowUnderwater = true;

    const Vector3f center = bodyCenter(actor);
    if (!WindBurst::burst(owner, level, center, settings, dynamic_cast<const ServerActor *>(&actor)))
        return;
    owner.spawnParticleEffect(level, "minecraft:wind_explosion_emitter", center);
    owner.playLevelSound(level, LevelSoundEvent::WIND_CHARGE_BURST, center);
}

MobEffectDeathEffects::MobEffectDeathEffects(const Actor &actor)
    : mWindCharged(actor.hasEffect(MobEffectId::WindCharged)), mWeaving(actor.hasEffect(MobEffectId::Weaving)),
      mOozing(actor.hasEffect(MobEffectId::Oozing)) {}

void MobEffectDeathEffects::apply(ServerNetworkHandler &owner, const Actor &actor) const {
    if (!mWindCharged && !mWeaving && !mOozing)
        return;

    Level &level = owner.getLevelFor(actor);
    if (mWindCharged)
        WindChargedMobEffect::onDeath(owner, level, actor);
    if (mWeaving)
        WeavingMobEffect::onDeath(level, actor);
    if (mOozing)
        OozingMobEffect::onDeath(owner, level, actor);
}

void RaidOmenMobEffect::onAdd(Actor &actor, const MobEffectInstance &) const {
    ServerPlayer *player = dynamic_cast<ServerPlayer *>(&actor);
    if (player == nullptr || player->isSpectator())
        return;

    const Vector3f &position = player->getPosition();
    player->gainRaidOmenAt(Vector3i((int32_t) std::floor(position.x), (int32_t) std::floor(position.y),
                                    (int32_t) std::floor(position.z)));
}

// any removal asks for the raid, milk and death included: the game does not check for expiry
void RaidOmenMobEffect::onRemove(Actor &actor, const MobEffectInstance &) const {
    ServerPlayer *player = dynamic_cast<ServerPlayer *>(&actor);
    if (player != nullptr && !player->isSpectator())
        player->getRaidState().onRaidOmenRemoved();
}

void InvisibilityMobEffect::onAdd(Actor &actor, const MobEffectInstance &) const {
    actor.getFlags().set(ActorFlag::Invisible, true);
}

void InvisibilityMobEffect::onRemove(Actor &actor, const MobEffectInstance &) const {
    actor.getFlags().set(ActorFlag::Invisible, false);
}

void LevitationMobEffect::onAdd(Actor &actor, const MobEffectInstance &) const {
    actor.getFlags().set(ActorFlag::HasGravity, false);
}

void LevitationMobEffect::onRemove(Actor &actor, const MobEffectInstance &) const {
    actor.getFlags().set(ActorFlag::HasGravity, true);
}

void LevitationMobEffect::tick(Actor &actor, const MobEffectInstance &instance, ServerNetworkHandler *) const {
    // players integrate levitation once per replayed input, catch-up steps included
    const auto *player = dynamic_cast<const ServerPlayer *>(&actor);
    if (player != nullptr && player->hasSimulatedVelocity())
        return;
    Vector3f motion = actor.getMotion();
    const float target = std::min(0.05f * (float) instance.level(), 0.5f);
    motion.y += (target - motion.y) * 0.5f;
    actor.setMotion(motion);
}

int32_t PoisonMobEffect::getApplyInterval(const MobEffectInstance &instance) const {
    return std::max(1, 25 >> std::min(instance.mAmplifier, 4));
}

void PoisonMobEffect::tick(Actor &actor, const MobEffectInstance &, ServerNetworkHandler *owner) const {
    if (mFatal || actor.getHealth() > 1.0f)
        applyEffectDamage(actor, 1.0f, owner);
}

int32_t RegenerationMobEffect::getApplyInterval(const MobEffectInstance &instance) const {
    return std::max(1, 50 >> std::min(instance.mAmplifier, 5));
}

void RegenerationMobEffect::tick(Actor &actor, const MobEffectInstance &, ServerNetworkHandler *) const {
    if (actor.getHealth() < actor.getMaxHealth())
        actor.heal(1.0f, HealCause::Regeneration);
}

void SaturationMobEffect::tick(Actor &actor, const MobEffectInstance &instance, ServerNetworkHandler *) const {
    actor.addFood((float) instance.level());
    actor.addSaturation((float) instance.level() * 2.0f);
}

int32_t WitherMobEffect::getApplyInterval(const MobEffectInstance &instance) const {
    return std::max(1, 40 >> std::min(instance.mAmplifier, 5));
}

void WitherMobEffect::tick(Actor &actor, const MobEffectInstance &, ServerNetworkHandler *owner) const {
    applyEffectDamage(actor, 1.0f, owner);
}

std::unique_ptr<MobEffect> MobEffectManager::create(MobEffectId id) {
    switch (id) {
        case MobEffectId::Absorption:
            return std::make_unique<AbsorptionMobEffect>();
        case MobEffectId::HealthBoost:
            return std::make_unique<HealthBoostMobEffect>();
        case MobEffectId::Hunger:
            return std::make_unique<HungerMobEffect>();
        case MobEffectId::InstantHealth:
            return std::make_unique<InstantHealthMobEffect>();
        case MobEffectId::InstantDamage:
            return std::make_unique<InstantDamageMobEffect>();
        case MobEffectId::Invisibility:
            return std::make_unique<InvisibilityMobEffect>();
        case MobEffectId::Levitation:
            return std::make_unique<LevitationMobEffect>();
        case MobEffectId::Poison:
            return std::make_unique<PoisonMobEffect>();
        case MobEffectId::FatalPoison:
            return std::make_unique<PoisonMobEffect>(true);
        case MobEffectId::Regeneration:
            return std::make_unique<RegenerationMobEffect>();
        case MobEffectId::Saturation:
            return std::make_unique<SaturationMobEffect>();
        case MobEffectId::Slowness:
            return std::make_unique<SlownessMobEffect>();
        case MobEffectId::Speed:
            return std::make_unique<SpeedMobEffect>();
        case MobEffectId::Wither:
            return std::make_unique<WitherMobEffect>();
        case MobEffectId::Strength:
            return std::make_unique<AttackDamageMobEffect>();
        case MobEffectId::RaidOmen:
            return std::make_unique<RaidOmenMobEffect>();
        case MobEffectId::WindCharged:
            return std::make_unique<WindChargedMobEffect>();
        case MobEffectId::Weaving:
            return std::make_unique<WeavingMobEffect>();
        case MobEffectId::Oozing:
            return std::make_unique<OozingMobEffect>();
        case MobEffectId::Infested:
            return std::make_unique<InfestedMobEffect>();
        case MobEffectId::Freezing:
            return std::make_unique<FreezingMobEffect>();
        default:
            return std::make_unique<MobEffect>();
    }
}

const MobEffect &MobEffectManager::effect(MobEffectId id) const {
    static std::unordered_map<int32_t, std::unique_ptr<MobEffect>> effects;
    const int32_t key = (int32_t) id;
    auto it = effects.find(key);
    if (it == effects.end())
        it = effects.emplace(key, create(id)).first;
    return *it->second;
}

std::unordered_map<int32_t, MobEffectInstance> &MobEffectManager::_effects() const {
    return mActor._mobEffects().mEffects;
}

const std::unordered_map<int32_t, MobEffectInstance> &MobEffectManager::getAll() const {
    return _effects();
}

void MobEffectManager::emit(const MobEffectInstance &instance, MobEffectEvent eventType) const {
    if (mEventCallback)
        mEventCallback(instance, eventType);
}

namespace {
    // false when a listener refuses the effect
    bool allowedByListeners(Actor &actor, const MobEffectInstance &instance) {
        EventBus *bus = actor.getEventBus();
        if (bus == nullptr || !bus->before().mActorEffectAdd.hasSubscribers())
            return true;

        ActorEffectAddBeforeEvent event(actor, instance);
        bus->before().mActorEffectAdd.emit(event);
        return !event.isCancelled();
    }
}

bool MobEffectManager::add(const MobEffectInstance &input) {
    return add(input, mActor.getEventBus());
}

bool MobEffectManager::add(const MobEffectInstance &input, EventBus *outcomes) {
    if (input.mId == MobEffectId::Freezing && FreezingMobEffect::isImmune(mActor))
        return false;
    if (!mActor.canBeAffected(input.mId))
        return false;
    if (input.mDuration == 0 && !input.mInfinite)
        return false;

    MobEffectInstance instance = input;
    if (sAddFilter && !sAddFilter(mActor, instance))
        return false;
    if (instance.mDuration == 0 && !instance.mInfinite)
        return false;

    instance.mAmplifier = std::clamp(instance.mAmplifier, 0, 255);
    const int32_t key = (int32_t) instance.mId;
    const auto existing = _effects().find(key);
    if (existing != _effects().end()
        && (instance.mAmplifier < existing->second.mAmplifier
            || (instance.mAmplifier == existing->second.mAmplifier && !instance.mInfinite
                && instance.mDuration <= existing->second.mDuration)))
        return false;
    if (!allowedByListeners(mActor, instance))
        return false;

    // found again: a listener can move the actor to another world
    auto &effects = _effects();
    const auto current = effects.find(key);
    if (current != effects.end()) {
        const MobEffectInstance previous = current->second;
        current->second = instance;
        effect(instance.mId).onRefresh(mActor, previous, instance);
        refreshDerivedAttributes();
        emit(instance, MobEffectEvent::Modify);
    } else {
        effects.emplace(key, instance);
        effect(instance.mId).onAdd(mActor, instance);
        refreshDerivedAttributes();
        emit(instance, MobEffectEvent::Add);
    }
    if (sAddListener)
        sAddListener(mActor, instance);
    if (outcomes != nullptr && mActor.isPlayer()) {
        auto &added = outcomes->after().mEffectAdd;
        if (added.hasSubscribers()) {
            EffectAddAfterEvent event(static_cast<ServerPlayer &>(mActor), (int32_t) instance.mId,
                                      instance.mAmplifier, instance.mDuration, instance.mInfinite,
                                      instance.mParticles, instance.mAmbient);
            added.emit(event);
        }
    }
    return true;
}

bool MobEffectManager::remove(MobEffectId id) {
    const auto found = _effects().find((int32_t) id);
    if (found == _effects().end())
        return false;
    const MobEffectInstance instance = found->second;
    effect(id).onRemove(mActor, instance);
    _effects().erase((int32_t) id);
    refreshDerivedAttributes();
    emit(instance, MobEffectEvent::Remove);
    return true;
}

void MobEffectManager::clear() {
    while (!_effects().empty())
        remove((MobEffectId) _effects().begin()->first);
}

Tag MobEffectManager::saveNbt() const {
    Tag list = Tag::ofList(Tag::Type::Compound);
    for (const auto &entry: _effects()) {
        const MobEffectInstance &effect = entry.second;
        Tag value = Tag::ofCompound();
        value.putByte("Id", (int8_t) effect.mId);
        value.putInt("Duration", effect.mDuration);
        value.putByte("Amplifier", (int8_t) effect.mAmplifier);
        value.putByte("Ambient", effect.mAmbient ? 1 : 0);
        value.putByte("ShowParticles", effect.mParticles ? 1 : 0);
        list.addToList(std::move(value));
    }
    return list;
}

std::vector<MobEffectInstance> MobEffectManager::readNbt(const Tag &data) {
    std::vector<MobEffectInstance> effects;
    const Tag *list = data.get(ACTIVE_EFFECTS_TAG);
    if (list == nullptr || !list->isList())
        return effects;

    for (const Tag &value: list->getList()) {
        if (!value.isCompound())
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
        effects.push_back(effect);
    }
    return effects;
}

void MobEffectManager::restore(const std::vector<MobEffectInstance> &effects) {
    bool restored = false;
    for (const MobEffectInstance &instance: effects) {
        if (instance.mDuration == 0)
            continue;
        _effects().insert_or_assign((int32_t) instance.mId, instance);
        restored = true;
        if (instance.mId != MobEffectId::HealthBoost)
            continue;
        // the maximum read back holds the boost: taken out of the base, so that it leaves with the effect
        ActorAttributes &attributes = mActor.getAttributes();
        const float health = mActor.getHealth();
        const float boost = 4.0f * (float) instance.level();
        attributes.setBaseMaximum(HEALTH, mActor.getMaxHealth() - boost);
        attributes.addMaximum(HEALTH, boost);
        attributes.setClamped(HEALTH, health);
    }
    if (restored)
        refreshDerivedAttributes();
}

void MobEffectManager::resetFreezing() {
    if (mFreezingTicks == 0)
        return;
    mFreezingTicks = 0;
    mFreezingDamageTicks = 0;
    refreshDerivedAttributes();
}

bool MobEffectManager::tick(int32_t tickDiff, ServerNetworkHandler *owner) {
    if (tickDiff <= 0 || _effects().empty() || !mActor.isAlive())
        return false;
    const float oldHealth = mActor.getHealth();
    const float oldFood = mActor.getFood();
    const float oldSaturation = mActor.getSaturation();
    const float oldExhaustion = mActor.getExhaustion();
    const float oldMaxHealth = mActor.getMaxHealth();
    const float oldMovement = mActor.getAttributes().get("minecraft:movement");
    const int64_t oldFlags = mActor.getFlags().getLowBits();
    const int64_t oldFlags2 = mActor.getFlags().getHighBits();
    // taken out while the tick runs: a nested tick starts from an empty buffer
    std::vector<int32_t> keys = std::move(mTickKeys);
    keys.clear();
    for (const auto &entry: _effects())
        keys.push_back(entry.first);
    std::vector<MobEffectId> expired;
    for (const int32_t key: keys) {
        const auto found = _effects().find(key);
        if (found == _effects().end())
            continue;
        // a copy: the effect's tick can hurt or heal, and the events that fire can move the actor to another world
        const MobEffectInstance instance = found->second;
        const MobEffect &type = effect(instance.mId);
        const int32_t interval = std::max(1, type.getApplyInterval(instance));
        const int32_t elapsed = instance.mInfinite ? 0 : instance.mDuration;
        if (type.isInstantaneous()) {
            type.tick(mActor, instance, owner);
            expired.push_back(instance.mId);
            continue;
        }
        if (elapsed % interval == 0)
            type.tick(mActor, instance, owner);
        const auto ticked = _effects().find(key);
        if (ticked == _effects().end() || ticked->second.mInfinite)
            continue;
        ticked->second.mDuration -= tickDiff;
        if (ticked->second.mDuration <= 0)
            expired.push_back(instance.mId);
    }
    for (MobEffectId id: expired)
        remove(id);
    mTickKeys = std::move(keys);
    return oldHealth != mActor.getHealth() || oldFood != mActor.getFood() || oldSaturation != mActor.getSaturation()
           || oldExhaustion != mActor.getExhaustion() || oldMaxHealth != mActor.getMaxHealth()
           || oldMovement != mActor.getAttributes().get("minecraft:movement")
           || oldFlags != mActor.getFlags().getLowBits() || oldFlags2 != mActor.getFlags().getHighBits();
}

bool MobEffectManager::has(MobEffectId id) const {
    return _effects().count((int32_t) id) != 0;
}

const MobEffectInstance *MobEffectManager::get(MobEffectId id) const {
    const auto &effects = _effects();
    const auto found = effects.find((int32_t) id);
    return found == effects.end() ? nullptr : &found->second;
}

float MobEffectManager::movementSpeedMultiplier() const {
    float multiplier = 1.0f;
    if (const MobEffectInstance *speed = get(MobEffectId::Speed))
        multiplier *= 1.0f + 0.2f * (float) speed->level();
    if (const MobEffectInstance *slowness = get(MobEffectId::Slowness))
        multiplier *= std::max(0.0f, 1.0f - 0.15f * (float) slowness->level());
    multiplier *= 1.0f - 0.5f * (float) mFreezingTicks / 140.0f;
    return multiplier;
}

void MobEffectManager::setMovementSpeedBonus(float bonus) {
    if (mMovementSpeedBonus == bonus)
        return;
    mMovementSpeedBonus = bonus;
    refreshDerivedAttributes();
}

// climbs 1/140 a tick, thaws 1/70 a tick
float MobEffectManager::advanceFreezing(bool rising) {
    if (!rising) {
        mFreezingDamageTicks = 0;
        if (mFreezingTicks == 0)
            return 0.0f;
        mFreezingTicks = std::max(0, mFreezingTicks - 2);
        refreshDerivedAttributes();
        return 0.0f;
    }
    bool damage = false;
    if (mFreezingTicks < 140) {
        ++mFreezingTicks;
        refreshDerivedAttributes();
        damage = mFreezingTicks == 140;
    } else if (++mFreezingDamageTicks >= 40) {
        mFreezingDamageTicks = 0;
        damage = true;
    }
    return damage ? (FreezingMobEffect::isVulnerable(mActor) ? 7.5f : 1.5f) : 0.0f;
}

bool FreezingMobEffect::isImmune(const Actor &actor) {
    return actor.isUndead() || dynamic_cast<const EnderDragon *>(&actor) != nullptr
           || std::string(actor.getIdentifier()) == "minecraft:frostbite";
}

bool FreezingMobEffect::isProtected(const Actor &actor) {
    const auto leather = [](const ItemStack &item) {
        if (item.mDefinition == nullptr || item.mCount <= 0)
            return false;
        const std::string &id = item.mDefinition->getIdentifier();
        const ItemData *data = ItemDataTable::find(id);
        return (data != nullptr && data->mArmorTier == (int32_t) ArmorTier::Leather)
               || id == "minecraft:leather_horse_armor";
    };
    if (const auto *player = dynamic_cast<const ServerPlayer *>(&actor)) {
        for (const ItemStack &item: player->getInventory().getArmorContents()) {
            if (leather(item))
                return true;
        }
    }
    if (const auto *mob = dynamic_cast<const MobActor *>(&actor)) {
        if (mob->getComponent("minecraft:freezing_immune") != nullptr)
            return true;
        for (int slot = MobEquipment::HEAD; slot <= MobEquipment::BODY; ++slot) {
            if (leather(mob->getEquipment().getSlot(slot)))
                return true;
        }
    }
    return false;
}

bool FreezingMobEffect::isVulnerable(const Actor &actor) {
    const auto *mob = dynamic_cast<const MobActor *>(&actor);
    return mob != nullptr && mob->getComponent("minecraft:freezing_vulnerable") != nullptr;
}

void MobEffectManager::refreshDerivedAttributes() {
    ActorAttributes &attributes = mActor.getAttributes();
    attributes.set(MOVEMENT, (attributes.getDefault(MOVEMENT) + mMovementSpeedBonus) * movementSpeedMultiplier());
    // the effects set and clear these flags as they come and go: without one, they belong to scripts and plugins
    if (has(MobEffectId::Invisibility))
        mActor.getFlags().set(ActorFlag::Invisible, true);
    if (has(MobEffectId::Levitation))
        mActor.getFlags().set(ActorFlag::HasGravity, false);
    mAttributesDirty = true;
}
