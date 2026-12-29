#include "World/Item/SpearItem.h"

#include "World/Item/ItemClassRegistry.h"

FALCON_REGISTER_ITEM(SpearItem, 80);

#include "World/Actor/ActorClassRegistry.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Actor/Component/HasTeleportedFlagComponent.h"
#include "World/Actor/RideSystem.h"
#include "World/Actor/ServerActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "Core/Math/AxisAlignedBB.h"
#include "World/Item/EnchantmentData.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Item/ItemNetworkIdTable.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "Protocol/Types/ItemDefinition.h"
#include "Protocol/Types/StartGameTypes.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "World/Level/Explosion.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace {
    // a player in survival needs more than this
    const float LUNGE_FOOD = 6.0f;
    const float LUNGE_PUSH_PER_LEVEL = 0.458f;
    const float TICKS_PER_SECOND = 20.0f;
    // the farthest reach of the item data, creative included
    const float SEARCH_RADIUS = 7.5f;
    const float SIGHT_STEP = 0.25f;

    constexpr int32_t HIT_INTERVAL = 11;

    struct DealKineticDamageComponent {
        std::vector<std::pair<int64_t, int32_t>> mHits;
    };

    float projectedSpeed(ServerNetworkHandler &owner, Actor &actor, const Vector3f &look) {
        Actor *moving = &actor;
        for (int depth = 0; moving->isRiding() && depth < 1024; ++depth) {
            Actor *vehicle = RideSystem::resolve(owner, moving->getVehicleId());
            if (vehicle == nullptr)
                break;
            moving = vehicle;
        }

        const Vector3f &position = moving->getPosition();
        const Vector3f &previous = moving->getPreviousPosition();
        Vector3f delta(position.x - previous.x, position.y - previous.y, position.z - previous.z);
        const auto entity = moving->getLevelEntity();
        if (entity && moving->isPlayer()) {
            const auto *sample = entity.try_get<PostTickPositionDeltaComponent>();
            if (sample != nullptr && sample->mTick >= owner.getCurrentTick() - 1 && sample->mPosition == position)
                delta = sample->mDelta;
        } else if (entity) {
            // mobs advance their previous position at the end of their tick, before the next player sweep
            auto &sample = entity.get_or_emplace<PostTickPositionDeltaComponent>();
            const int64_t tick = owner.getCurrentTick();
            if (sample.mTick != tick) {
                if (position == previous && sample.mTick == tick - 1 && moving->getFlags().get(ActorFlag::Moving)
                    && !entity.all_of<HasTeleportedFlagComponent>())
                    delta = Vector3f(position.x - sample.mPosition.x, position.y - sample.mPosition.y,
                                     position.z - sample.mPosition.z);
                sample = {tick, position, delta};
            }
            delta = sample.mDelta;
        }
        return delta.x * TICKS_PER_SECOND * look.x + delta.y * TICKS_PER_SECOND * look.y
               + delta.z * TICKS_PER_SECOND * look.z;
    }

    const Tag *itemComponent(const std::string &identifier, const char *name) {
        const ItemNetworkIdEntry *entry = ItemNetworkIdTable::find(identifier);
        const Tag *components = entry == nullptr ? nullptr : entry->mComponents.get("components");
        return components == nullptr ? nullptr : components->get(name);
    }

    SpearItem::Reach readReach(const Tag *component) {
        SpearItem::Reach reach;
        if (component == nullptr)
            return reach;
        reach.mMargin = component->getFloat("hitbox_margin", reach.mMargin);
        if (const Tag *range = component->get("reach"); range != nullptr) {
            reach.mMin = range->getFloat("min", reach.mMin);
            reach.mMax = range->getFloat("max", reach.mMax);
        }
        if (const Tag *range = component->get("creative_reach"); range != nullptr) {
            reach.mCreativeMin = range->getFloat("min", reach.mCreativeMin);
            reach.mCreativeMax = range->getFloat("max", reach.mCreativeMax);
        }
        return reach;
    }

    SpearItem::Conditions readConditions(const Tag *conditions) {
        if (conditions == nullptr)
            return {};
        return {conditions->getShort("max_duration"), conditions->getFloat("min_speed"),
                conditions->getFloat("min_relative_speed")};
    }

    SpearItem::Charge readCharge(const std::string &identifier) {
        const char *const name = "minecraft:kinetic_weapon";
        SpearItem::Charge charge;
        const Tag *component = itemComponent(identifier, name);
        // the game wraps it in a compound of its own name
        if (component != nullptr && component->get(name) != nullptr)
            component = component->get(name);
        charge.mReach = readReach(component);
        if (component == nullptr)
            return charge;
        charge.mDelayTicks = component->getShort("delay", 0);
        charge.mDamageMultiplier = component->getFloat("damage_multiplier", charge.mDamageMultiplier);
        charge.mDamageModifier = component->getFloat("damage_modifier", charge.mDamageModifier);
        charge.mDamage = readConditions(component->get("damage_conditions"));
        charge.mKnockback = readConditions(component->get("knockback_conditions"));
        charge.mDismount = readConditions(component->get("dismount_conditions"));
        return charge;
    }

    // how far along the ray it enters the box, negative when it misses; 0 from inside
    float rayEntry(const AxisAlignedBB &box, const Vector3f &from, const Vector3f &direction, float length) {
        const float origin[3] = {from.x, from.y, from.z};
        const float ray[3] = {direction.x, direction.y, direction.z};
        const float low[3] = {box.mMinX, box.mMinY, box.mMinZ};
        const float high[3] = {box.mMaxX, box.mMaxY, box.mMaxZ};
        float enter = 0.0f;
        float leave = length;
        for (int axis = 0; axis < 3; ++axis) {
            if (std::fabs(ray[axis]) < 1.0e-6f) {
                if (origin[axis] < low[axis] || origin[axis] > high[axis])
                    return -1.0f;
                continue;
            }
            const float first = (low[axis] - origin[axis]) / ray[axis];
            const float second = (high[axis] - origin[axis]) / ray[axis];
            enter = std::max(enter, std::min(first, second));
            leave = std::min(leave, std::max(first, second));
            if (enter > leave)
                return -1.0f;
        }
        return enter;
    }

    std::string tierNameOf(const std::string &identifier) {
        const size_t colon = identifier.find(':');
        return colon == std::string::npos ? identifier : identifier.substr(colon + 1);
    }
}

SpearItem::SpearItem(const Item &base)
        : Item(base), mTierName(tierNameOf(base.getIdentifier())),
          mJabReach(readReach(itemComponent(base.getIdentifier(), "minecraft:piercing_weapon"))),
          mCharge(readCharge(base.getIdentifier())) {}

bool SpearItem::matches(const std::string &identifier) {
    static const std::string suffix = "_spear";
    return identifier.size() > suffix.size()
           && identifier.compare(identifier.size() - suffix.size(), suffix.size(), suffix) == 0;
}

float SpearItem::getKineticDamage(float speed) const {
    return (float) getAttackDamage() * 1.5f + speed * 3.0f;
}

float SpearItem::getChargeDamage(float speed) const {
    return std::max(0.0f, std::floor(speed * mCharge.mDamageMultiplier + mCharge.mDamageModifier));
}

std::vector<uint64_t> SpearItem::findTargets(ServerNetworkHandler &owner, ServerPlayer &player,
                                             const Reach &reach) const {
    const float nearest = player.isCreative() ? reach.mCreativeMin : reach.mMin;
    const float farthest = player.isCreative() ? reach.mCreativeMax : reach.mMax;
    const Vector3f eye = player.getEyePosition();
    const Vector3f look = player.getLookDirection();
    // the reach starts away from the eye: what stands closer is not hit
    const Vector3f from(eye.x + look.x * nearest, eye.y + look.y * nearest, eye.z + look.z * nearest);

    const float side = reach.mMargin * 0.5f;
    std::vector<std::pair<float, uint64_t>> found;
    const auto consider = [&](const Actor &candidate) {
        const AxisAlignedBB box = ActorPushSystem::shownBoxOf(candidate).expand(side, side, side);
        const float entry = rayEntry(box, from, look, farthest - nearest);
        if (entry < 0.0f)
            return;
        const float distance = nearest + entry;
        if (Explosion::isRayCollidingWithBlocks(owner.getLevelFor(player), eye.x, eye.y, eye.z,
                                                eye.x + look.x * distance, eye.y + look.y * distance,
                                                eye.z + look.z * distance, SIGHT_STEP))
            return;
        found.emplace_back(entry, candidate.getRuntimeId());
    };

    owner.forEachActorNear(player.getPosition(), SEARCH_RADIUS, [&](ServerActor &candidate) {
        if (candidate.isAlive() && !candidate.isDead() && !candidate.isProjectile() && candidate.sharesLevelWith(player)
            && !(player.isRiding() && candidate.getUniqueId() == player.getVehicleId()))
            consider(candidate);
    });

    for (auto &entry: owner.getPlayers()) {
        ServerPlayer &candidate = entry.second;
        if (&candidate == &player || !candidate.isSpawned() || candidate.isDead() || candidate.isCreative()
            || candidate.isSpectator() || !candidate.sharesLevelWith(player))
            continue;
        if (!owner.getWorldFor(candidate).getOverworld().getGameRules().getBool("pvp"))
            continue;
        consider(candidate);
    }

    std::sort(found.begin(), found.end(),
              [](const auto &left, const auto &right) { return left.first < right.first; });
    std::vector<uint64_t> targets;
    targets.reserve(found.size());
    for (const auto &entry: found)
        targets.push_back(entry.second);
    return targets;
}

bool SpearItem::Conditions::active(int32_t ticks) const {
    return ticks >= 0 && (mDuration < 0 || ticks < mDuration);
}

bool SpearItem::Conditions::matches(int32_t ticks, float speed, float relativeSpeed) const {
    constexpr float epsilon = std::numeric_limits<float>::epsilon();
    return active(ticks) && (std::fabs(mMinSpeed) <= epsilon || speed >= mMinSpeed)
           && (std::fabs(mMinRelativeSpeed) <= epsilon || relativeSpeed >= mMinRelativeSpeed);
}

// what the ids still name: a hit can remove an actor or add one
Actor *SpearItem::resolveTarget(ServerNetworkHandler &owner, uint64_t runtimeId) const {
    if (ServerActor *actor = owner.getActorByRuntimeId(runtimeId); actor != nullptr)
        return actor->isAlive() ? actor : nullptr;
    for (auto &entry: owner.getPlayers()) {
        if (entry.second.getRuntimeId() == runtimeId)
            return entry.second.isDead() ? nullptr : &entry.second;
    }
    return nullptr;
}

bool SpearItem::applySpearDamage(ServerNetworkHandler &owner, ServerPlayer &attacker, Actor &target,
                                 float damage, bool knockback) const {
    ActorDamageSource source = ActorDamageSource::attack("death.attack.player", target.getName(), attacker,
                                                         attacker.getName(), attacker.getPosition());
    if (!knockback)
        source.withoutKnockback();
    bool hurt = false;
    if (ServerPlayer *victim = dynamic_cast<ServerPlayer *>(&target)) {
        const DamageResult result = owner.hurt(*victim, damage, source);
        hurt = result == DamageResult::Dealt || result == DamageResult::Absorbed;
    } else if (ServerActor *actor = dynamic_cast<ServerActor *>(&target)) {
        hurt = owner.damageActor(*actor, damage, source);
    }
    if (hurt)
        attacker.exhaust(attacker.getExhaustionCosts().mAttack);
    return hurt;
}

bool SpearItem::getLungeImpulse(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                                Vector3f &impulse) const {
    const int32_t lungeLevel = ItemEnchantments::getLevel(item, EnchantmentIds::LUNGE);
    if (lungeLevel <= 0)
        return false;

    if (player.isRiding() || player.getFlags().get(ActorFlag::Swimming) || player.getFlags().get(ActorFlag::Gliding))
        return false;

    if (LiquidBlocksFetch::at(owner.getLevelFor(player), player.getPosition()).water)
        return false;

    const int32_t gameType = player.getGameType();
    const bool finiteResources = gameType == (int32_t) GameType::Survival || gameType == (int32_t) GameType::Adventure;
    if (finiteResources && player.getFood() <= LUNGE_FOOD)
        return false;

    // never made longer: the steeper the look the weaker the push, none straight up or down
    const Vector3f direction = player.getLookDirection();
    const float push = LUNGE_PUSH_PER_LEVEL * (float) lungeLevel;
    impulse = Vector3f(direction.x * push, 0.0f, direction.z * push);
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
    if (const auto entity = player.getLevelEntity())
        entity.remove<DealKineticDamageComponent>();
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
    const std::vector<uint64_t> targets = findTargets(owner, player, mJabReach);
    if (!targets.empty()) {
        for (const uint64_t id: targets) {
            if (Actor *target = resolveTarget(owner, id))
                applySpearDamage(owner, player, *target, (float) getAttackDamage());
        }
        owner.playLevelSound(level, "item." + mTierName + ".attack_hit", player.getPosition(), "minecraft:player");
    } else {
        owner.playLevelSound(level, "item." + mTierName + ".attack_miss", player.getPosition(), "minecraft:player");
    }

    owner.damagePlayerHeldItem(player, 1);
    return true;
}

void SpearItem::onUsingTick(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                            int32_t elapsedTicks) const {
    const int32_t ticks = elapsedTicks - mCharge.mDelayTicks;
    // sample movement on the tick before the first possible hit
    if (ticks != -1 && !mCharge.mDamage.active(ticks) && !mCharge.mKnockback.active(ticks)
        && !mCharge.mDismount.active(ticks))
        return;

    const auto entity = player.getLevelEntity();
    if (!entity)
        return;
    const Vector3f look = player.getLookDirection();
    const float speed = projectedSpeed(owner, player, look);
    bool struck = false;
    for (const uint64_t id: findTargets(owner, player, mCharge.mReach)) {
        Actor *target = resolveTarget(owner, id);
        if (target == nullptr)
            continue;
        const float relative = speed - projectedSpeed(owner, *target, look);
        const bool damage = mCharge.mDamage.matches(ticks, speed, relative);
        const bool push = mCharge.mKnockback.matches(ticks, speed, relative);
        const bool dismount = target->isRiding() && mCharge.mDismount.matches(ticks, speed, relative);
        if (!damage && !push && !dismount)
            continue;

        const int64_t uniqueId = target->getUniqueId();
        auto &hits = entity.get_or_emplace<DealKineticDamageComponent>().mHits;
        std::erase_if(hits, [ticks](const auto &hit) { return ticks - hit.second >= HIT_INTERVAL; });
        if (std::any_of(hits.begin(), hits.end(), [uniqueId](const auto &hit) { return hit.first == uniqueId; }))
            continue;

        if (dismount) {
            RideSystem::dismount(owner, *target, false);
            target = resolveTarget(owner, id);
        }
        bool landed = dismount;
        if (target != nullptr && damage) {
            const float amount = player.getDefinition().getUnarmedDamage() + getChargeDamage(relative)
                                 + target->getMeleeEnchantmentBonus(owner.getLevelFor(*target), item);
            landed = applySpearDamage(owner, player, *target, player.applyAttackEffects(amount), push) || landed;
        } else if (target != nullptr && push) {
            owner.knockBackFrom(*target, ActorDamageSource::attack("death.attack.player", target->getName(), player,
                                                                  player.getName(), player.getPosition()), 0.0f);
            landed = true;
        }
        if (entity != player.getLevelEntity())
            break;
        if (landed) {
            entity.get_or_emplace<DealKineticDamageComponent>().mHits.emplace_back(uniqueId, ticks);
            struck = true;
        }
    }
    if (struck)
        owner.playLevelSound(owner.getLevelFor(player), "item." + mTierName + ".attack_hit", player.getPosition(),
                             "minecraft:player");
}

ItemReleaseResult SpearItem::onStopUsing(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                                         int32_t elapsedTicks) const {
    (void) owner;
    (void) item;
    (void) elapsedTicks;
    if (const auto entity = player.getLevelEntity())
        entity.remove<DealKineticDamageComponent>();

    // releasing only ends the sweep
    return ItemReleaseResult::Stopped;
}
