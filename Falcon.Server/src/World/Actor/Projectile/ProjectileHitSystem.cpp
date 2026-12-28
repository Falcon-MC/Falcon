#include "World/Actor/Projectile/ProjectileHitSystem.h"

#include "Core/Event/EventBus.h"
#include "Core/Json/Json.h"
#include "Core/Math/MathConstants.h"
#include "Core/Math/VectorMath.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/LevelEventPacket.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "Protocol/Packets/MovePlayerPacket.h"
#include "Server/PropertiesSettings.h"
#include "World/Actor/ActorDamageSource.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Definition/KnockbackRules.h"
#include "World/Actor/Mob/Hostile/WitchActor.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/MobEffect.h"
#include "World/Actor/Player/PlayerAchievements.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/Projectile/ProjectileActor.h"
#include "World/Actor/Projectile/ProjectileOnHit.h"
#include "World/Item/PotionEffects.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/BlockState.h"
#include "World/Level/Block/Components/PlacementOrientation.h"
#include "World/Level/Block/Systems/FireSystem.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Block/Systems/PrecipitationSystem.h"
#include "World/Level/Explosion.h"
#include "World/Level/GameRules.h"
#include "World/Level/Level.h"
#include "World/Level/LevelSoundEventIds.h"
#include "World/Level/Vibration/GameEvent.h"
#include "World/Level/WindBurst.h"
#include "World/Level/World.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace {
    const int32_t TICKS_PER_SECOND = 20;
    // LevelEvent ParticlesProjectileHit: the particle type is its data
    const int32_t PARTICLE_EVENT = 2009;
    // LevelEvent ParticlesTeleport where the pearl lands, SoundTeleport where the thrower leaves and arrives
    const int32_t LEVEL_EVENT_PARTICLES_TELEPORT = 2013;
    const int32_t LEVEL_EVENT_SOUND_TELEPORT = 1032;
    // drawn with the item in the high half of the data, whose number changes with the client
    const int32_t PARTICLE_ICON_CRACK = 14;
    const int32_t DEFAULT_SPLASH_COLOR = 0x00385dc6;
    const int32_t WATER_POTION = 0;

    const float POWER_BASE_SHARE = 1.25f;
    const float POWER_LEVEL_SHARE = 0.25f;
    const float IMPALING_DAMAGE_PER_LEVEL = 2.5f;
    const float MOST_PIERCING_LEVELS = 4.0f;
    const float DIFFICULTY_DAMAGE = 0.11f;
    const float RANDOM_DAMAGE = 0.25f;
    const float CRITICAL_BASE = 2.0f;
    const float PUNCH_FORCE_PER_LEVEL = 1.6f;
    const float PUNCH_MOB_SHARE = 0.4f;
    const float PUNCH_PUSH_SHARE = 0.6f;
    const float PUNCH_PUSH_LIFT = 0.1f;
    const float ARROW_EFFECT_SHARE = 0.125f;
    const int32_t SHORTEST_EFFECT = 21;
    const float BOUNCE_SHARE = -0.1f;
    const float BOUNCE_LEAST_TURN = 170.0f;
    const float BOUNCE_TURN_SPAN = 20.0f;
    const float STOP_SHARE = -0.01f;
    const float SHIELD_SPEED = 0.5f;
    const float SPLASH_RANGE = 4.0f;
    const float BABY_SCALE = 0.5f;
    const float OWNER_TELEPORT_DAMAGE = 5.0f;
    const int32_t CLOUD_WAIT_TIME = 10;
    // a burst starts outside the struck face so the block does not shield nearby actors
    const float BURST_FACE_OFFSET = 0.25f;
    const float DEFAULT_EXPLOSION_POWER = 3.0f;

    const char *const TELEPORT_DEATH_KEY = "death.fell.accident.generic";
    const char *const TRIDENT_DEATH_KEY = "death.attack.trident";
    const char *const BREEZE_WIND_CHARGE = "minecraft:breeze_wind_charge_projectile";
    const char *const BREEZE_WIND_CHARGE_PARTICLE = "minecraft:breeze_wind_explosion_emitter";
    const char *const BREEZE_WIND_CHARGE_SOUND = "breeze_wind_charge.burst";
    const char *const WIND_CHARGE_PARTICLE = "minecraft:wind_explosion_emitter";

    // what the target made of the impact damage
    struct Outcome {
        bool mStruck = false;
        // hurt for real, or given an effect: it wears the projectile
        bool mCounts = false;
        bool mInvulnerable = false;
        bool mBlocked = false;
    };

    std::mt19937 &hitRandom() {
        static thread_local std::mt19937 random(std::random_device{}());
        return random;
    }

    float roll() {
        return std::uniform_real_distribution<float>(0.0f, 1.0f)(hitRandom());
    }

    // the death message, as the game picks it by the projectile's type
    const char *deathMessageOf(const ServerActor &projectile) {
        const std::string &identifier = projectile.getTypeId();
        if (identifier == "minecraft:small_fireball" || identifier == "minecraft:dragon_fireball")
            return "death.attack.fireball";
        if (identifier == "minecraft:shulker_bullet")
            return "death.attack.bullet";
        if (identifier == "minecraft:llama_spit")
            return "death.attack.spit";
        if (identifier == "minecraft:thrown_trident")
            return TRIDENT_DEATH_KEY;
        return "death.attack.arrow";
    }

    bool isLiving(const Actor &actor) {
        return actor.isPlayer() || dynamic_cast<const MobActor *>(&actor) != nullptr;
    }

    bool flag(const json::Value *object, const char *key, bool fallback) {
        const json::Value *value = object == nullptr ? nullptr : object->get(key);
        return value == nullptr ? fallback : value->boolean(fallback);
    }

    const json::Value *componentOf(const std::string &identifier, const char *name) {
        const json::Value *definition = EntityDefinitions::find(identifier);
        const json::Value *components = definition == nullptr ? nullptr : definition->get("components");
        return components == nullptr ? nullptr : components->get(name);
    }

    // the minecraft:explode of the groups the definition_event adds; null when it adds none
    const json::Value *explosionOf(const std::string &identifier) {
        const json::Value *definition = EntityDefinitions::find(identifier);
        const json::Value *projectile = componentOf(identifier, "minecraft:projectile");
        const json::Value *onHit = projectile == nullptr ? nullptr : projectile->get("on_hit");
        const json::Value *definitionEvent = onHit == nullptr ? nullptr : onHit->get("definition_event");
        const json::Value *trigger = definitionEvent == nullptr ? nullptr : definitionEvent->get("event_trigger");
        const json::Value *eventName = trigger == nullptr ? nullptr : trigger->get("event");
        const json::Value *events = definition == nullptr ? nullptr : definition->get("events");
        const json::Value *groups = definition == nullptr ? nullptr : definition->get("component_groups");
        if (eventName == nullptr || events == nullptr || groups == nullptr)
            return nullptr;

        const json::Value *event = events->get(eventName->string());
        const json::Value *add = event == nullptr ? nullptr : event->get("add");
        const json::Value *names = add == nullptr ? nullptr : add->get("component_groups");
        if (names == nullptr)
            return nullptr;

        for (const std::unique_ptr<json::Value> &name: names->mArray) {
            const json::Value *group = groups->get(name->string());
            const json::Value *explode = group == nullptr ? nullptr : group->get("minecraft:explode");
            if (explode != nullptr)
                return explode;
        }
        return nullptr;
    }

    void burn(ServerNetworkHandler &owner, Actor &source, Actor &target, int32_t ticks) {
        if (ticks <= 0 || target.isFireImmune() || target.hasEffect(MobEffectId::FireResistance))
            return;
        const int32_t duration = owner.allowCombustion(target, ticks, &source);
        if (duration <= 0)
            return;
        target.setFireTicks(duration);
        target.setOnFire(true);
        if (auto *actor = dynamic_cast<ServerActor *>(&target))
            owner.syncActorFlags(*actor);
        else if (auto *player = dynamic_cast<ServerPlayer *>(&target))
            owner._sendEntityData(*player);
    }

    bool isWet(ServerNetworkHandler &owner, const Actor &actor) {
        Level &level = owner.getLevelFor(actor);
        const Vector3f &feet = actor.getPosition();
        return LiquidBlocksFetch::at(level, feet).water
               || PrecipitationSystem::isRainingOn(level, Vector3i((int32_t) std::floor(feet.x),
                                                                   (int32_t) std::floor(feet.y),
                                                                   (int32_t) std::floor(feet.z)));
    }

    float impactDamage(ServerNetworkHandler &owner, ServerActor &projectile,
                       const ProjectileOnHit::ImpactDamage &impact, const Actor &target) {
        using Randomization = ProjectileOnHit::DifficultyRandomization;
        ProjectileData &data = projectile.getProjectileData();
        const Vector3f &motion = projectile.getMotion();
        const float speed = std::sqrt(motion.x * motion.x + motion.y * motion.y + motion.z * motion.z);

        float damage = impact.mMinimum + (impact.mMaximum - impact.mMinimum) * roll();
        float extra = 0.0f;
        if (impact.mRandomization != Randomization::None)
            extra = (float) (int32_t) owner.getProperties().getDifficulty() * DIFFICULTY_DAMAGE
                    + std::normal_distribution<float>(0.0f, 1.0f)(hitRandom()) * RANDOM_DAMAGE;
        if (impact.mRandomization == Randomization::Multiplicative)
            damage += speed * (extra + impact.mPowerMultiplier);
        else
            damage += speed * impact.mPowerMultiplier + extra;

        if (data.mPowerLevel > 0)
            damage *= POWER_BASE_SHARE + POWER_LEVEL_SHARE * (float) data.mPowerLevel;
        if (data.mImpalingLevel > 0 && isWet(owner, target))
            damage += IMPALING_DAMAGE_PER_LEVEL * (float) data.mImpalingLevel;

        // a shield takes most of a piercing hit and ends the projectile
        const auto *player = dynamic_cast<const ServerPlayer *>(&target);
        if (data.mPiercingLevel > 0 && player != nullptr && player->isBlockingWithShield()) {
            damage *= (float) data.mPiercingLevel / MOST_PIERCING_LEVELS;
            data.mHitsLeft = 0;
        }

        if (impact.mCeiled)
            damage = std::ceil(damage);
        if (data.mCritical) {
            damage += (0.5f * damage + CRITICAL_BASE) * roll();
            damage = std::min(std::max(damage, (float) impact.mMinimumCritical), (float) impact.mMaximumCritical);
        }

        const auto *actor = dynamic_cast<const ServerActor *>(&target);
        const bool chosen = impact.mFilter.empty() || (actor != nullptr && actor->getTypeId() == impact.mFilter);
        return chosen ? std::max(damage, 0.0f) : 0.0f;
    }

    void punch(ServerNetworkHandler &owner, const ServerActor &projectile, Actor &target, int32_t level) {
        const Vector3f motion = projectile.getMotion();
        const float speed = std::sqrt(motion.x * motion.x + motion.z * motion.z);
        if (speed <= 0.0f)
            return;

        const float force = PUNCH_FORCE_PER_LEVEL * (float) level;
        if (isLiving(target)) {
            KnockbackPreset preset;
            preset.mHorizontalPower = force * PUNCH_MOB_SHARE;
            preset.mVerticalPower = force * PUNCH_MOB_SHARE;
            owner.knockBack(target, motion.x, motion.z, preset);
            return;
        }
        const auto *actor = dynamic_cast<const ServerActor *>(&target);
        if (actor == nullptr || !actor->isPushable())
            return;
        Vector3f pushed = target.getMotion();
        pushed.x += motion.x * force * PUNCH_PUSH_SHARE / speed;
        pushed.y += PUNCH_PUSH_LIFT;
        pushed.z += motion.z * force * PUNCH_PUSH_SHARE / speed;
        target.setMotion(pushed);
    }

    // the target can be gone after it: a hit breaks a boat or an end crystal at once
    Outcome dealDamage(ServerNetworkHandler &owner, ServerActor &projectile,
                       const ProjectileOnHit::ImpactDamage &impact, const Vector3f &hitPosition, Actor &target) {
        Outcome outcome;
        // nothing at all happens to a blaze a small fireball reaches
        if (impact.mCatchFire && target.isFireImmune())
            return outcome;

        const int64_t targetId = target.getUniqueId();
        const float damage = impactDamage(owner, projectile, impact, target);
        ActorDamageSource source =
                owner.projectileHitSource(projectile, target, deathMessageOf(projectile), hitPosition);
        // a trident's own message keeps the projectile cause the arrow message gives
        if (source.mDeathMessageKey == TRIDENT_DEATH_KEY)
            source.withCause("projectile");
        source.mKnocksBack = impact.mKnockback;

        bool landed = false;
        if (auto *player = dynamic_cast<ServerPlayer *>(&target)) {
            const DamageResult result = owner.hurt(*player, damage, source);
            landed = result == DamageResult::Dealt || result == DamageResult::Absorbed;
            outcome.mBlocked = result == DamageResult::Blocked;
            outcome.mInvulnerable = player->isCreative() || player->isSpectator();
        } else if (auto *actor = dynamic_cast<ServerActor *>(&target)) {
            outcome.mInvulnerable = actor->isInvulnerable();
            const bool stops = actor->stopsProjectiles();
            landed = owner.damageActor(*actor, damage, source, projectile.getProjectileData().mLootingLevel);
            if (stops)
                projectile.getProjectileData().mHitsLeft = 1;
        }

        const ProjectileData &data = projectile.getProjectileData();
        outcome.mStruck = true;
        outcome.mCounts = (landed && damage > 0.0f) || data.mPotionId >= 0;
        if (owner.getEntity(targetId) != &target)
            return outcome;

        if (data.mPunchLevel > 0
            && (landed || (impact.mPushesBlocking && (outcome.mBlocked || outcome.mInvulnerable))))
            punch(owner, projectile, target, data.mPunchLevel);
        if (landed && target.isAlive()) {
            if (impact.mCatchFire)
                burn(owner, projectile, target,
                     (int32_t) (projectile.getProjectileComponent().mOnFireTime * (float) TICKS_PER_SECOND));
            burn(owner, projectile, target, projectile.getProjectileData().mFlameTicks);
        }
        return outcome;
    }

    void giveEffects(ServerNetworkHandler &owner, const std::vector<ProjectileOnHit::Effect> &effects, Actor &target) {
        const size_t difficulty = (size_t) std::clamp((int32_t) owner.getProperties().getDifficulty(), 0, 3);
        for (const ProjectileOnHit::Effect &effect: effects) {
            MobEffectInstance instance;
            instance.mId = effect.mId;
            instance.mAmplifier = effect.mAmplifier;
            instance.mDuration = effect.mDurations[difficulty];
            if (instance.mDuration >= SHORTEST_EFFECT)
                owner.addEffect(target, instance);
        }
    }

    void givePotion(ServerNetworkHandler &owner, Actor &target, int32_t potionId, float durationShare,
                    float instantShare) {
        if (auto *player = dynamic_cast<ServerPlayer *>(&target))
            owner.applyPotionEffects(*player, potionId, durationShare, instantShare);
        else if (auto *actor = dynamic_cast<ServerActor *>(&target))
            owner.applyPotionEffects(*actor, potionId, durationShare, instantShare);
    }

    int32_t thrownPotionOf(const ServerActor &projectile) {
        const auto *potion = dynamic_cast<const PotionActor *>(&projectile);
        return potion == nullptr ? -1 : potion->getPotionId();
    }

    // the glass, the drops and the sound of a bottle that breaks, in the color of the potion
    void breakBottle(ServerNetworkHandler &owner, Level &level, const Vector3f &position, int32_t color) {
        owner.broadcastLevelEvent(level, LevelEventPacket::ParticleSplash, position, color);
    }

    // everybody whose box is within 4 blocks across and 2 up and down, the less the farther
    void splash(ServerNetworkHandler &owner, ServerActor &projectile, const ProjectileHit &hit) {
        const int32_t potionId = std::max(0, thrownPotionOf(projectile));
        Level &level = owner.getLevelFor(projectile);
        const Vector3f center = hit.mPosition;
        breakBottle(owner, level, center, getPotionEffects(potionId).empty() ? DEFAULT_SPLASH_COLOR
                                                                             : getPotionColor(potionId));

        const float margin = ProjectileActor::reachMargin(projectile);
        const auto shareOf = [&](const Actor &actor, float width, float height) {
            const Vector3f &feet = actor.getPosition();
            const float half = width * 0.5f + margin;
            const float dx = std::max(std::fabs(center.x - feet.x) - half, 0.0f);
            const float dz = std::max(std::fabs(center.z - feet.z) - half, 0.0f);
            const float dy = std::max(std::max(feet.y - margin - center.y, center.y - feet.y - height - margin), 0.0f);
            if (dy > SPLASH_RANGE * 0.5f || dx > SPLASH_RANGE || dz > SPLASH_RANGE)
                return 0.0f;
            const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (distance >= SPLASH_RANGE)
                return 0.0f;
            return &actor == hit.mTarget ? 1.0f : 1.0f - distance / SPLASH_RANGE;
        };

        // an instant damage can kill: gathered first
        std::vector<std::pair<int64_t, float>> reached;
        for (auto &entry: owner.getPlayers()) {
            const ServerPlayer &player = entry.second;
            if (!player.isSpawned() || player.isDead() || player.isSpectator() || !player.isIn(level))
                continue;
            const float share = shareOf(player, player.getBodyWidth(), player.getBodyHeight());
            if (share > 0.0f)
                reached.emplace_back(player.getUniqueId(), share);
        }
        owner.forEachActorNear(center, SPLASH_RANGE + owner.getWidestActorHalfWidth(), [&](ServerActor &actor) {
            if (!actor.hasKind<MobFlagComponent>() || !actor.isAlive() || !actor.isIn(level))
                return;
            const ActorSize size = actor.getSize();
            const float share = shareOf(actor, size.mWidth, size.mHeight);
            if (share > 0.0f)
                reached.emplace_back(actor.getUniqueId(), share);
        });
        const std::vector<PotionEffect> effects = getPotionEffects(potionId);
        const bool poisons = std::any_of(effects.begin(), effects.end(),
                                         [](const PotionEffect &effect) { return effect.mId == MobEffectId::Poison; });
        auto *thrower = poisons ? dynamic_cast<ServerPlayer *>(owner.getEntity(projectile.getOwnerUniqueId()))
                                : nullptr;
        for (const auto &[uniqueId, share]: reached) {
            Actor *actor = owner.getEntity(uniqueId);
            if (actor == nullptr)
                continue;
            givePotion(owner, *actor, potionId, share, share);
            if (thrower != nullptr && dynamic_cast<WitchActor *>(actor) != nullptr)
                PlayerAchievements::award(owner, *thrower, AchievementId::TasteOfYourOwnMedicine);
            if (potionId == WATER_POTION && actor->hasKind<MobFlagComponent>())
                static_cast<MobActor &>(*actor).onWaterSplashed(owner);
        }
    }

    // plain water alone, on the fire it lands in and the four beside
    void douse(Level &level, const ServerActor &projectile, const BlockClipHit &block) {
        const int32_t potionId = thrownPotionOf(projectile);
        if (potionId != WATER_POTION)
            return;

        const auto putOut = [&level](const Vector3i &at) {
            const BlockState *state = level.peekBlockPtr(at.x, at.y, at.z);
            if (state != nullptr && FireSystem::matches(state->mName) && !level.isSpawnProtected(at))
                level.setBlock(at, BlockState(BlockNames::AIR), true);
        };
        const Vector3i face = PlacementOrientation::faceOffset(block.mFace);
        const Vector3i beside(block.mBlock.x + face.x, block.mBlock.y + face.y, block.mBlock.z + face.z);
        putOut(beside);
        putOut(Vector3i(beside.x, beside.y, beside.z - 1));
        putOut(Vector3i(beside.x, beside.y, beside.z + 1));
        putOut(Vector3i(beside.x - 1, beside.y, beside.z));
        putOut(Vector3i(beside.x + 1, beside.y, beside.z));
    }

    void freezeWater(Level &level, const Vector3f &hitPosition, const ProjectileOnHit::Freeze &freeze) {
        static const BlockState ICE("minecraft:ice");
        const Vector3f center = freeze.mSnapped ? Vector3f(std::floor(hitPosition.x) + 0.5f,
                                                           std::floor(hitPosition.y) + 0.5f,
                                                           std::floor(hitPosition.z) + 0.5f)
                                                : hitPosition;
        const float size = freeze.mSize;
        const int32_t reach = (int32_t) std::ceil(size);
        for (int32_t x = (int32_t) std::floor(center.x) - reach; x <= (int32_t) std::floor(center.x) + reach; ++x) {
            for (int32_t y = (int32_t) std::floor(center.y) - reach; y <= (int32_t) std::floor(center.y) + reach; ++y) {
                for (int32_t z = (int32_t) std::floor(center.z) - reach; z <= (int32_t) std::floor(center.z) + reach;
                     ++z) {
                    const float dx = (float) x + 0.5f - center.x;
                    const float dy = (float) y + 0.5f - center.y;
                    const float dz = (float) z + 0.5f - center.z;
                    const bool inside = freeze.mSphere ? dx * dx + dy * dy + dz * dz <= size * size
                                                       : std::fabs(dx) <= size && std::fabs(dy) <= size
                                                                 && std::fabs(dz) <= size;
                    // water and flowing water only: a waterlogged block keeps its water
                    const std::string &name = level.getBlockState(x, y, z).mName;
                    if (inside && (name == "minecraft:water" || name == "minecraft:flowing_water")
                        && !level.isSpawnProtected(Vector3i(x, y, z)))
                        level.setBlock(Vector3i(x, y, z), ICE, true);
                }
            }
        }
    }

    void leaveCloud(ServerNetworkHandler &owner, ServerActor &projectile, const ProjectileOnHit::AoeCloud &cloud,
                    const Vector3f &position) {
        Level &level = owner.getLevelFor(projectile);
        const int32_t thrown = thrownPotionOf(projectile);
        ServerNetworkHandler::AreaEffectCloudSettings settings;
        settings.mPotionId = thrown >= 0 ? thrown : cloud.mPotionId;
        settings.mRadius = cloud.mRadius;
        settings.mRadiusOnUse = cloud.mRadiusOnUse;
        // the game spreads the opposite of a use over the whole life
        settings.mRadiusPerTick = cloud.mDuration > 0 ? -cloud.mRadiusOnUse / (float) cloud.mDuration : 0.0f;
        settings.mWaitTime = CLOUD_WAIT_TIME;
        settings.mDuration = cloud.mDuration;
        settings.mReapplicationDelay = cloud.mReapplicationDelay;
        settings.mParticle = thrown >= 0 ? AREA_EFFECT_CLOUD_POTION_PARTICLE : cloud.mParticle;
        if (!cloud.mAffectsOwner)
            settings.mOwnerUniqueId = projectile.getOwnerUniqueId();
        owner.spawnAreaEffectCloud(level, position, settings);
        breakBottle(owner, level, position, getPotionEffects(settings.mPotionId).empty()
                                                    ? DEFAULT_SPLASH_COLOR : getPotionColor(settings.mPotionId));
    }

    void hatch(ServerNetworkHandler &owner, ServerActor &projectile, const ProjectileOnHit::SpawnChance &spawn,
               const Vector3f &position) {
        if (spawn.mIdentifier.empty() || roll() > spawn.mFirstChance)
            return;
        const int32_t count = roll() <= spawn.mSecondChance ? spawn.mSecondCount : spawn.mFirstCount;
        Level &level = owner.getLevelFor(projectile);
        for (int32_t index = 0; index < count; ++index) {
            if (spawn.mBaby)
                owner.spawnBabyActor(level, spawn.mIdentifier, position, BABY_SCALE);
            else
                owner.spawnActor(level, spawn.mIdentifier, position);
        }
    }

    // target: what it met, null for a block or once it is gone
    void teleportOwner(ServerNetworkHandler &owner, ServerActor &projectile, const ProjectileHit &hit, Actor *target) {
        const int64_t ownerId = projectile.getOwnerUniqueId();
        // the game puffs the particles only for a pearl whose thrower is still in the world
        if (owner.getEntity(ownerId) == nullptr)
            return;

        Level &level = owner.getLevelFor(projectile);
        if (target != nullptr) {
            const ActorDamageSource source = owner.projectileHitSource(projectile, *target, deathMessageOf(projectile),
                                                                       hit.mPosition);
            if (auto *struckPlayer = dynamic_cast<ServerPlayer *>(target))
                owner.hurt(*struckPlayer, 0.0f, source);
            else if (auto *struck = dynamic_cast<ServerActor *>(target))
                owner.damageActor(*struck, 0.0f, source, 0);
        }
        owner.broadcastLevelEvent(level, LEVEL_EVENT_PARTICLES_TELEPORT, hit.mPosition, 0);

        for (auto &entry: owner.getPlayers()) {
            ServerPlayer &shooter = entry.second;
            if (shooter.getUniqueId() != ownerId)
                continue;

            // the game sends the thrower where the pearl was the tick before it hit
            Vector3f destination = projectile.getProjectileData().mMoveStart.value_or(hit.mPosition);
            EventSignal<ActorTeleportBeforeEvent> &teleport = owner.getEventBus().before().mActorTeleport;
            if (teleport.hasSubscribers()) {
                ActorTeleportBeforeEvent event(shooter, destination, TeleportCause::EnderPearl);
                teleport.emit(event);
                if (event.isCancelled())
                    return;
            }
            const Vector3f from = shooter.getPosition();
            shooter.teleport(owner, destination, MovePlayerTeleportationCause::Behavior);
            owner.broadcastLevelEvent(level, LEVEL_EVENT_SOUND_TELEPORT, from, 0);
            owner.broadcastLevelEvent(level, LEVEL_EVENT_SOUND_TELEPORT, shooter.getPosition(), 0);
            owner.hurt(shooter, OWNER_TELEPORT_DAMAGE,
                       ActorDamageSource::environment(TELEPORT_DEATH_KEY, shooter.getName()));
            return;
        }
    }

    void burstWind(ServerNetworkHandler &owner, ServerActor &projectile, const ProjectileHit &hit) {
        Vector3f center = hit.mPosition;
        if (hit.mBlock.has_value()) {
            const Vector3i normal = PlacementOrientation::faceOffset(hit.mBlock->mFace);
            center.x += (float) normal.x * BURST_FACE_OFFSET;
            center.y += (float) normal.y * BURST_FACE_OFFSET;
            center.z += (float) normal.z * BURST_FACE_OFFSET;
        }

        Level &level = owner.getLevelFor(projectile);
        const bool breeze = projectile.getTypeId() == BREEZE_WIND_CHARGE;
        WindBurst::Settings settings;
        if (const json::Value *explode = componentOf(projectile.getTypeId(), "minecraft:explode"))
            settings = WindBurst::fromComponent(*explode);
        settings.mNeedsMobGriefing = breeze;
        if (!WindBurst::burst(owner, level, center, settings, &projectile))
            return;

        owner.spawnParticleEffect(level, breeze ? BREEZE_WIND_CHARGE_PARTICLE : WIND_CHARGE_PARTICLE, center);
        if (breeze)
            owner.playLevelSound(level, BREEZE_WIND_CHARGE_SOUND, center);
        else
            owner.playLevelSound(level, LevelSoundEvent::WIND_CHARGE_BURST, center);
    }

    // a channeling trident calls a bolt on the actor it hit, in the open during a storm
    void callLightning(ServerNetworkHandler &owner, ServerActor &projectile, const Vector3f &hitPosition,
                       const Actor &target) {
        Level &level = owner.getLevelFor(projectile);
        Level &overworld = owner.getWorldOf(level).getOverworld();
        if (!level.hasSkyLight() || !overworld.isThundering()
            || (int32_t) std::floor(hitPosition.y)
                       < level.getHeightAt((int32_t) std::floor(hitPosition.x), (int32_t) std::floor(hitPosition.z)))
            return;

        const Actor *shooter = owner.getEntity(projectile.getOwnerUniqueId());
        if (shooter == nullptr
            || (shooter->isPlayer() && target.isPlayer() && !overworld.getGameRules().getBool("pvp")))
            return;

        const Vector3f &at = target.getPosition();
        const Vector3f struck(std::floor(at.x), std::floor(at.y), std::floor(at.z));
        owner.strikeLightning(level, struck);
        owner.playLevelSound(level, LevelSoundEvent::TRIDENT_THUNDER, struck);
    }

    Vector3f lookOf(const Actor &actor) {
        const Vector3f rotation = actor.getRotation();
        const float pitch = rotation.x * MathConstants::DEGREES_TO_RADIANS_F;
        const float yaw = rotation.y * MathConstants::DEGREES_TO_RADIANS_F;
        return Vector3f(-std::sin(yaw) * std::cos(pitch), -std::sin(pitch), std::cos(yaw) * std::cos(pitch));
    }

    Vector3f scaled(const Vector3f &vector, float share) {
        return Vector3f(vector.x * share, vector.y * share, vector.z * share);
    }
}

bool ProjectileHitSystem::strike(ServerNetworkHandler &owner, ServerActor &projectile, const ProjectileHit &hit) {
    // kept through the callbacks of a hit, which can replace the settings
    const std::shared_ptr<const ProjectileOnHit> effects = projectile.getProjectileComponent().mOnHit;
    if (effects == nullptr)
        return true;

    const ProjectileOnHit &onHit = *effects;
    const int64_t projectileId = projectile.getUniqueId();
    const int64_t targetId = hit.mTarget == nullptr ? -1 : hit.mTarget->getUniqueId();
    const auto gone = [&] { return owner.getActor(projectileId) != &projectile; };
    // a hit can remove what it struck
    const auto target = [&]() -> Actor * {
        return hit.mTarget != nullptr && owner.getEntity(targetId) == hit.mTarget ? hit.mTarget : nullptr;
    };

    // a fireball is sent back where the shooter looks, a shulker bullet breaks
    auto *struckProjectile = dynamic_cast<ProjectileActor *>(hit.mTarget);
    if (struckProjectile != nullptr) {
        if (Actor *shooter = owner.getEntity(projectile.getOwnerUniqueId()))
            struckProjectile->onMeleeHit(owner, *shooter);
    }

    Outcome outcome;
    if (onHit.mImpactDamage.has_value() && hit.mTarget != nullptr) {
        if (struckProjectile != nullptr)
            outcome.mStruck = true;
        else
            outcome = dealDamage(owner, projectile, *onHit.mImpactDamage, hit.mPosition, *hit.mTarget);
        // a listener removed it
        if (gone())
            return false;
        projectile.getProjectileData().mDamageDone = outcome.mStruck;
    }

    Actor *living = target();
    if (living != nullptr && !isLiving(*living))
        living = nullptr;

    const int32_t arrowPotion = projectile.getProjectileData().mPotionId;
    if (onHit.mArrowEffect.has_value() && living != nullptr && living->isAlive() && arrowPotion >= 0
        && (onHit.mArrowEffect->mOnBlocking || !outcome.mBlocked))
        givePotion(owner, *living, arrowPotion, ARROW_EFFECT_SHARE, 1.0f);

    if (onHit.mCatchFire.has_value()) {
        if (hit.mBlock.has_value()) {
            Level &level = owner.getLevelFor(projectile);
            const Actor *shooter = owner.getEntity(projectile.getOwnerUniqueId());
            if (!onHit.mCatchFire->mNeedsGriefing || shooter == nullptr || !isLiving(*shooter)
                || level.getGameRules().getBool("mobgriefing")) {
                const Vector3i face = PlacementOrientation::faceOffset(hit.mBlock->mFace);
                const Vector3i &block = hit.mBlock->mBlock;
                FireSystem::ignite(owner, level, Vector3i(block.x + face.x, block.y + face.y, block.z + face.z));
            }
        } else if (Actor *struck = target(); struck != nullptr && struck->isAlive() && !outcome.mBlocked) {
            burn(owner, projectile, *struck,
                 (int32_t) (projectile.getProjectileComponent().mOnFireTime * (float) TICKS_PER_SECOND));
        }
    }

    if (onHit.mDousesFire && hit.mBlock.has_value())
        douse(owner.getLevelFor(projectile), projectile, *hit.mBlock);
    if (onHit.mFreeze.has_value())
        freezeWater(owner.getLevelFor(projectile), hit.mPosition, *onHit.mFreeze);
    if (onHit.mGrantXp.has_value()) {
        const ProjectileOnHit::GrantXp &xp = *onHit.mGrantXp;
        Level &level = owner.getLevelFor(projectile);
        const int32_t amount = std::uniform_int_distribution<int32_t>(
                xp.mMinimum, std::max(xp.mMinimum, xp.mMaximum - 1))(hitRandom());
        owner.spawnExperienceOrbs(level, hit.mPosition, amount);
        breakBottle(owner, level, hit.mPosition, DEFAULT_SPLASH_COLOR);
    }
    if (living != nullptr && living->isAlive())
        giveEffects(owner, onHit.mMobEffects, *living);
    if (onHit.mParticle.has_value() && onHit.mParticle->mType != 0 && onHit.mParticle->mType != PARTICLE_ICON_CRACK
        && (hit.mTarget != nullptr ? onHit.mParticle->mOnActor : onHit.mParticle->mOnOther)) {
        for (int32_t index = 0; index < onHit.mParticle->mCount; ++index)
            owner.broadcastLevelEvent(owner.getLevelFor(projectile), PARTICLE_EVENT, hit.mPosition,
                                      onHit.mParticle->mType);
    }
    if (onHit.mAoeCloud.has_value())
        leaveCloud(owner, projectile, *onHit.mAoeCloud, hit.mPosition);
    if (onHit.mSpawnChance.has_value())
        hatch(owner, projectile, *onHit.mSpawnChance, hit.mPosition);
    if (onHit.mStickInGround.has_value() && hit.mBlock.has_value()) {
        // the block can have gone with the hit: it flies on, stopped
        const Vector3i &block = hit.mBlock->mBlock;
        const BlockState *state = owner.getLevelFor(projectile).peekBlockPtr(block.x, block.y, block.z);
        if (state != nullptr && state->mName != BlockNames::AIR)
            owner.plantProjectile(projectile, block, hit.mPosition, onHit.mStickInGround->mShakeTicks);
    }
    if (onHit.mTeleportsOwner)
        teleportOwner(owner, projectile, hit, target());
    if (onHit.mThrownPotionEffect)
        splash(owner, projectile, hit);
    if (onHit.mWindBurst)
        burstWind(owner, projectile, hit);
    if (gone())
        return false;

    ProjectileComponent &settings = projectile.getProjectileComponent();
    ProjectileData &data = settings.mData;
    if (explosionOf(projectile.getTypeId()) != nullptr) {
        data.mHeldAfterHit = true;
        projectile.setPosition(hit.mPosition);
        projectile.setMotion(Vector3f());
    }

    bool usedUp = onHit.mRemoved || onHit.mWindBurst;
    if (outcome.mStruck) {
        const ProjectileOnHit::ImpactDamage &impact = *onHit.mImpactDamage;
        if (outcome.mCounts)
            settings.mShouldBounce = ProjectileComponent::Bounce::No;
        if (outcome.mCounts || !impact.mDestroyRequiresDamage)
            --data.mHitsLeft;
        if (impact.mDestroyOnHit && data.mHitsLeft <= 0) {
            usedUp = true;
        } else if (settings.mShouldBounce == ProjectileComponent::Bounce::IfNoDamageDealt
                   || (settings.mShouldBounce == ProjectileComponent::Bounce::IfInvulnerable
                       && outcome.mInvulnerable)) {
            projectile.setMotion(scaled(projectile.getMotion(), BOUNCE_SHARE));
            Vector3f rotation = projectile.getRotation();
            rotation.y = VectorMath::wrapDegrees(rotation.y + BOUNCE_LEAST_TURN + BOUNCE_TURN_SPAN * roll());
            rotation.z = rotation.y;
            projectile.setRotation(rotation);
        }
    }

    Level &level = owner.getLevelFor(projectile);
    if (hit.mBlock.has_value()) {
        // an unset hit_ground_sound is the hit_sound
        const int32_t sound = settings.mHitGroundSound != LevelSoundEventIds::UNDEFINED ? settings.mHitGroundSound
                                                                                        : settings.mHitSound;
        if (sound != LevelSoundEventIds::UNDEFINED)
            owner.playLevelSound(level, LevelSoundEventIds::nameOf(sound), hit.mPosition, projectile.getTypeId());
        return usedUp && !data.mHeldAfterHit;
    }

    // from where the projectile is, as for a block, which its caller posts with the block
    level.postGameEvent(GameEvents::PROJECTILE_LAND, hit.mPosition, &projectile);

    const auto *player = dynamic_cast<const ServerPlayer *>(target());
    if (player != nullptr && (player->isCreative() || player->isSpectator()))
        return usedUp && !data.mHeldAfterHit;

    if (settings.mHitSound != LevelSoundEventIds::UNDEFINED)
        owner.playLevelSound(level, LevelSoundEventIds::nameOf(settings.mHitSound), hit.mPosition,
                             projectile.getTypeId());

    if (outcome.mBlocked && player != nullptr) {
        // it goes back where the shield looks, and can hurt whoever shot it; a loyal trident keeps its thrower
        projectile.setMotion(scaled(lookOf(*player), SHIELD_SPEED));
        if (data.mLoyaltyLevel <= 0)
            projectile.setOwnerUniqueId(player->getUniqueId());
        data.mHitsOwner = true;
        data.mWaitingHit.reset();
    } else if (settings.mStopOnHurt) {
        projectile.setMotion(scaled(projectile.getMotion(), STOP_SHARE));
    }

    if (settings.mLightning && hit.mTarget != nullptr) {
        if (const Actor *struck = target(); struck != nullptr && isLiving(*struck))
            callLightning(owner, projectile, hit.mPosition, *struck);
    }
    return usedUp && !data.mHeldAfterHit;
}

void ProjectileHitSystem::explodeHeld(ServerNetworkHandler &owner, ServerActor &projectile) {
    const json::Value *explode = explosionOf(projectile.getTypeId());
    if (explode == nullptr)
        return;

    Level &level = owner.getLevelFor(projectile);
    const Vector3f hitPosition = projectile.getPosition();
    const json::Value *power = explode->get("power");
    Explosion explosion(owner, level, hitPosition,
                        power == nullptr ? DEFAULT_EXPLOSION_POWER : power->number(DEFAULT_EXPLOSION_POWER),
                        &projectile, false);

    const bool griefing = level.getGameRules().getBool("mobgriefing");
    explosion.setIncendiary(flag(explode, "causes_fire", false)
                            && (!flag(explode, "fire_affected_by_griefing", false) || griefing));

    // allow_underwater off: under water the blast leaves the blocks
    const bool underwater = LiquidBlocksFetch::at(level, hitPosition).water;
    if (flag(explode, "breaks_blocks", true) && (!flag(explode, "destroy_affected_by_griefing", false) || griefing)
        && (!underwater || flag(explode, "allow_underwater", false)))
        explosion.explode();
    else
        explosion.explodeWithoutBlocks();
}
