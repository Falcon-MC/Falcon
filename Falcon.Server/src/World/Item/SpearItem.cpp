#include "World/Item/SpearItem.h"

#include "World/Item/ItemClassRegistry.h"

FALCON_REGISTER_ITEM(SpearItem, 80);

#include "World/Actor/ActorClassRegistry.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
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

#include <algorithm>
#include <cmath>
#include <utility>

namespace {
    const float MINIMUM_LUNGE_FOOD = 6.0f;
    const float TICKS_PER_SECOND = 20.0f;
    // the farthest reach of the item data, creative included
    const float SEARCH_RADIUS = 7.5f;
    const float SIGHT_STEP = 0.25f;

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
        if (const Tag *conditions = component->get("damage_conditions"); conditions != nullptr) {
            charge.mDamageTicks = conditions->getShort("max_duration", 0);
            charge.mMinRelativeSpeed = conditions->getFloat("min_relative_speed", charge.mMinRelativeSpeed);
        }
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
    return (float) getAttackDamage() + speed * mCharge.mDamageMultiplier + mCharge.mDamageModifier;
}

float SpearItem::getJabDamage(const ItemStack &item) const {
    const int32_t lungeLevel = ItemEnchantments::getLevel(item, EnchantmentIds::LUNGE);
    return (float) getAttackDamage() + (float) lungeLevel * 1.5f;
}

std::vector<uint64_t> SpearItem::findTargets(ServerNetworkHandler &owner, ServerPlayer &player,
                                             const Reach &reach) const {
    const float nearest = player.isCreative() ? reach.mCreativeMin : reach.mMin;
    const float farthest = player.isCreative() ? reach.mCreativeMax : reach.mMax;
    const Vector3f eye = player.getEyePosition();
    const Vector3f look = player.getLookDirection();
    // the reach starts away from the eye: what stands closer is not hit
    const Vector3f from(eye.x + look.x * nearest, eye.y + look.y * nearest, eye.z + look.z * nearest);

    std::vector<std::pair<float, uint64_t>> found;
    const auto consider = [&](const Actor &candidate) {
        const AxisAlignedBB box =
                ActorPushSystem::boundingBoxOf(candidate).expand(reach.mMargin, reach.mMargin, reach.mMargin);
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

float SpearItem::closingSpeedOf(ServerNetworkHandler &owner, const ServerPlayer &player, const Actor &target) const {
    // a rider charges at its mount's speed; a player at the way made this tick, their velocity already slowed by the
    // ground
    const ServerActor *vehicle = player.isRiding() ? owner.getActor(player.getVehicleId()) : nullptr;
    const Vector3f &position = player.getPosition();
    const Vector3f &previous = player.getPreviousPosition();
    const Vector3f holder = vehicle != nullptr ? vehicle->getMotion()
                                               : Vector3f(position.x - previous.x, position.y - previous.y,
                                                          position.z - previous.z);
    const Vector3f other = target.getMotion();
    const Vector3f direction = player.getLookDirection();
    return ((holder.x - other.x) * direction.x + (holder.y - other.y) * direction.y
            + (holder.z - other.z) * direction.z)
           * TICKS_PER_SECOND;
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
    return hurt;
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
    const std::vector<uint64_t> targets = findTargets(owner, player, mJabReach);
    if (!targets.empty()) {
        for (const uint64_t id: targets) {
            if (Actor *target = resolveTarget(owner, id))
                applySpearDamage(owner, player, *target, getJabDamage(item));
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
    (void) item;
    if (elapsedTicks < mCharge.mDelayTicks || elapsedTicks > mCharge.mDelayTicks + mCharge.mDamageTicks)
        return;

    bool struck = false;
    for (const uint64_t id: findTargets(owner, player, mCharge.mReach)) {
        Actor *target = resolveTarget(owner, id);
        // the one just hit is left alone for its half second
        if (target == nullptr || target->getNoDamageTicks() > 0)
            continue;
        const float speed = closingSpeedOf(owner, player, *target);
        if (speed >= mCharge.mMinRelativeSpeed)
            struck = applySpearDamage(owner, player, *target, getChargeDamage(speed)) || struck;
    }
    if (struck)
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
