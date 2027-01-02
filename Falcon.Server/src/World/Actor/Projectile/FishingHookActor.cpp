#include "World/Actor/Projectile/FishingHookActor.h"

#include "Core/Math/MathConstants.h"
#include "World/Actor/ActorClassRegistry.h"
#include "World/Actor/ActorDamageSource.h"
#include "World/Actor/RideSystem.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/LevelGen/Biome/BiomeChunkGenDataRegistry.h"
#include "World/Level/Storage/Loot/LootItems.h"
#include "World/Level/Storage/Loot/LootTable.h"
#include "World/Level/Storage/Loot/LootTableRegistry.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/ActorEventPacket.h"
#include "Protocol/Types/EntityDataMap.h"
#include "World/Actor/Movement/MovementConstants.h"
#include "Core/Math/VectorMath.h"
#include "Core/Event/EventBus.h"
#include "Server/PropertiesSettings.h"

#include <algorithm>
#include <cmath>
#include <random>

FALCON_REGISTER_ACTOR(FishingHookActor, FishingHookActor::IDENTIFIER);

namespace {
    const char *const FISHING_ROD = "minecraft:fishing_rod";
    const char *const FISHING_LOOT = "gameplay/fishing.json";
    const char *const JUNGLE_FISHING_LOOT = "gameplay/jungle_fishing.json";
    const char *const JUNGLE_TAG = "jungle";
    const char *const HOOK_DEATH_KEY = "death.attack.arrow";

    // client-side particles: fish swimming toward the hook, the bite, a fish teasing it
    const EntityEventType FISH_HOOK_BUBBLE = (EntityEventType) 12;
    const EntityEventType FISH_HOOK_HOOK = (EntityEventType) 13;
    const EntityEventType FISH_HOOK_TEASE = (EntityEventType) 14;

    const int32_t FISH_X_DATA_ID = 33;
    const int32_t FISH_Z_DATA_ID = 34;
    const int32_t FISH_ANGLE_DATA_ID = 35;

    const float CAST_SPEED = 1.3f;
    // from the eyes of the angler, turned with it but not tilted
    const float CAST_FORWARD = 0.15f;
    const float CAST_DROP = 0.3784f;

    const int32_t WATER_SLICES = 5;
    const float WATER_PULL = 0.04f;
    const float AIR_DRAG = 0.92f;
    // it flies as a projectile too: a second move at the same speed each tick, then this
    const float FLIGHT_AIR_DRAG = 0.99f;
    const float FLIGHT_WATER_DRAG = 0.6f;
    const float FLIGHT_GRAVITY = 0.05f;
    const float HALF_WIDTH = 0.075f;
    const int32_t CONTACT_STEPS = 20;
    const float FLOAT_DRAG = 0.9f;
    const float FLOAT_DAMPING = 0.8f;
    const float FLOAT_LIFT = 0.05f;
    const float FLOAT_MAX_RISE = 0.15f;
    const float SUBMERGED_DEPTH = 1.01f;
    const float BOB_STEP = 0.1f;
    const float BOB_AMPLITUDE = 0.035f;
    const float HIT_GROW = 0.3f;
    const float HOOKED_HEIGHT_RATIO = 0.8f;

    const float MAX_ANGLER_DISTANCE_SQUARED = 1024.0f;

    const float RAIN_BONUS_CHANCE = 0.25f;
    const float COVERED_PENALTY_CHANCE = 0.5f;
    const int32_t BITE_WINDOW_BASE = 10;
    const int32_t BITE_WINDOW_RANGE = 20;
    const float NIBBLE_JOLT = -0.5f;
    const float FISH_ANGLE_DRIFT = 1.0f / 512.0f;
    const float FISH_OFFSET_SCALE = 0.1f;
    const float FISH_ANGLE_RANGE = 360.0f;
    const float RADIANS_TO_DEGREES = 57.295776f;
    const int32_t APPROACH_BASE = 20;
    const int32_t APPROACH_RANGE = 60;
    const float TEASE_DISTANCE_BASE = 25.0f;
    const float TEASE_DISTANCE_RANGE = 35.0f;
    const float TEASE_CHANCE_BASE = 0.15f;
    const int32_t LURE_BASE_SECONDS = 5;
    const int32_t LURE_RANGE_SECONDS = 25;
    const int32_t LURE_SECONDS_PER_LEVEL = 5;
    const float SCHOOL_SPEEDUP = 0.25f;
    const float SCHOOL_RADIUS = 8.0f;
    const int32_t TICKS_PER_SECOND = 20;

    const int32_t DURABILITY_FISH = 1;
    const int32_t DURABILITY_IN_GROUND = 2;
    const int32_t DURABILITY_ACTOR = 3;
    const int32_t EXPERIENCE_RANGE = 5;

    const float PULL_STRENGTH = 0.1f;
    const float PULL_LIFT = 0.08f;

    // WaterAnimal actor type (0x2300) in 1.26.52: fish bite sooner
    const char *const WATER_ANIMALS[] = {"minecraft:squid",        "minecraft:glow_squid", "minecraft:dolphin",
                                         "minecraft:cod",          "minecraft:salmon",     "minecraft:pufferfish",
                                         "minecraft:tropicalfish", "minecraft:tadpole",    "minecraft:nautilus"};

    std::mt19937 &hookRandom() {
        static std::mt19937 generator(std::random_device{}());
        return generator;
    }

    float randomFloat() {
        return std::uniform_real_distribution<float>(0.0f, 1.0f)(hookRandom());
    }

    int32_t randomInt(int32_t bound) {
        return std::uniform_int_distribution<int32_t>(0, bound - 1)(hookRandom());
    }

    float randomGaussian() {
        return std::normal_distribution<float>(0.0f, 1.0f)(hookRandom());
    }

    bool isWaterAnimal(const std::string &identifier) {
        for (const char *const animal: WATER_ANIMALS) {
            if (identifier == animal)
                return true;
        }
        return false;
    }

    using VectorMath::distanceSquared;
}

void FishingHookActor::fillSpawnMetadata(EntityDataMap &metadata) const {
    // the client draws the line from the actor in the owner data
    EntityDataEntry entry;
    entry.mId = ActorFlags::OWNER_DATA_ID;
    entry.mFormat = EntityDataFormat::Long;
    entry.mLongValue = mAnglerUniqueId;
    metadata.mEntries.push_back(entry);
}

bool FishingHookActor::isOwnedBy(const ServerPlayer &player) const {
    return !mExpired && getOwnerUniqueId() == player.getUniqueId();
}

void FishingHookActor::cast(ServerNetworkHandler &owner, ServerPlayer &angler) {
    (void) owner;
    setOwnerUniqueId(angler.getUniqueId());
    mAnglerUniqueId = angler.getUniqueId();

    const Vector3f &rotation = angler.getRotation();
    const float pitch = rotation.x * MathConstants::DEGREES_TO_RADIANS_F;
    const float yaw = rotation.y * MathConstants::DEGREES_TO_RADIANS_F;
    const Vector3f forward(-std::sin(yaw), 0.0f, std::cos(yaw));
    setMotion(Vector3f(forward.x * std::cos(pitch) * CAST_SPEED, -std::sin(pitch) * CAST_SPEED,
                       forward.z * std::cos(pitch) * CAST_SPEED));

    Vector3f position = angler.getPosition();
    position.x += forward.x * CAST_FORWARD;
    position.y += angler.getEyeHeight() - CAST_DROP;
    position.z += forward.z * CAST_FORWARD;
    setPosition(position);
}

void FishingHookActor::tick(ServerNetworkHandler &owner) {
    if (mExpired)
        return;

    ServerPlayer *angler = _findAngler(owner);
    if (angler == nullptr || !_anglerKeepsHook(*angler)) {
        mExpired = true;
        return;
    }

    Level &level = owner.getLevelFor(*this);
    if (mHookedUniqueId != 0) {
        _tickHooked(owner);
        return;
    }

    if (mInGround)
        return;

    const Vector3f &position = getPosition();
    if (level.getLiquidInfo((int32_t) std::floor(position.x), (int32_t) std::floor(position.y),
                            (int32_t) std::floor(position.z))
                .lava) {
        mExpired = true;
        return;
    }

    const float waterFraction = _waterFraction(level);
    const Vector3f previous = position;
    _move(level, waterFraction);

    if (!mInGround && waterFraction > 0.0f)
        _tickCatching(owner, level, *angler);

    owner.broadcastActorMove(*this);

    // last: a listener of the hit can remove the hook
    if (!mInGround && waterFraction <= 0.0f)
        _tryHookActor(owner, previous, getPosition());
}

ServerPlayer *FishingHookActor::_findAngler(ServerNetworkHandler &owner) const {
    for (auto &entry: owner.getPlayers()) {
        ServerPlayer &player = entry.second;
        if (player.getUniqueId() == getOwnerUniqueId())
            return player.isSpawned() && !player.isDead() ? &player : nullptr;
    }
    return nullptr;
}

bool FishingHookActor::_anglerKeepsHook(const ServerPlayer &angler) const {
    const ItemStack &held = angler.getInventory().getItemInHand();
    return angler.sharesLevelWith(*this) && held.mDefinition != nullptr
           && held.mDefinition->getIdentifier() == FISHING_ROD
           && distanceSquared(getPosition(), angler.getPosition()) <= MAX_ANGLER_DISTANCE_SQUARED;
}

void FishingHookActor::_tickHooked(ServerNetworkHandler &owner) {
    Actor *hooked = RideSystem::resolve(owner, mHookedUniqueId);
    if (hooked == nullptr || !hooked->isAlive() || !hooked->sharesLevelWith(*this)) {
        _setHooked(owner, 0);
        return;
    }

    Vector3f position = hooked->getPosition();
    const ServerPlayer *player = dynamic_cast<const ServerPlayer *>(hooked);
    const float height = player != nullptr ? player->getBodyHeight()
                                           : static_cast<ServerActor *>(hooked)->getSize().mHeight;
    position.y += height * HOOKED_HEIGHT_RATIO;
    setPosition(position);
    setMotion(hooked->getMotion());
    owner.broadcastActorMove(*this);
}

float FishingHookActor::_waterFraction(Level &level) const {
    const Vector3f &position = getPosition();
    const float sliceHeight = getSize().mHeight / (float) WATER_SLICES;
    const int32_t x = (int32_t) std::floor(position.x);
    const int32_t z = (int32_t) std::floor(position.z);

    float fraction = 0.0f;
    for (int32_t slice = 0; slice < WATER_SLICES; ++slice) {
        const int32_t y = (int32_t) std::floor(position.y + sliceHeight * ((float) slice + 0.5f));
        if (level.getLiquidInfo(x, y, z).water)
            fraction += 1.0f / (float) WATER_SLICES;
    }
    return fraction;
}

void FishingHookActor::_move(Level &level, float waterFraction) {
    mBobTime += BOB_STEP;

    const Vector3f previous = getPosition();
    const int32_t blockX = (int32_t) std::floor(previous.x);
    const int32_t blockY = (int32_t) std::floor(previous.y);
    const int32_t blockZ = (int32_t) std::floor(previous.z);

    float surfaceDepth = 0.0f;
    float bob = 0.0f;
    if (level.getLiquidInfo(blockX, blockY, blockZ).water) {
        if (level.getLiquidInfo(blockX, blockY + 1, blockZ).water) {
            surfaceDepth = SUBMERGED_DEPTH;
        } else {
            surfaceDepth = (float) blockY - previous.y + 1.0f;
            bob = (std::sin(mBobTime) + 1.0f) * BOB_AMPLITUDE;
        }
    }

    float drag = AIR_DRAG;
    Vector3f motion = getMotion();
    float vertical = motion.y + (waterFraction * 2.0f - 1.0f) * WATER_PULL;
    if (surfaceDepth != 0.0f) {
        drag *= FLOAT_DRAG;
        vertical = std::min(vertical * FLOAT_DAMPING + FLOAT_LIFT, (surfaceDepth - bob) * FLOAT_MAX_RISE);
    }
    motion = Vector3f(motion.x * drag, vertical * drag, motion.z * drag);

    const bool inWater = level.getLiquidInfo(blockX, blockY, blockZ).water;
    const auto free = [&](const Vector3f &at) {
        return !level.isSolidAt((int32_t) std::floor(at.x), (int32_t) std::floor(at.y), (int32_t) std::floor(at.z));
    };
    for (int32_t step = 0; step < 2; ++step) {
        const Vector3f from = getPosition();
        const auto along = [&](float share) {
            return Vector3f(from.x + motion.x * share, from.y + motion.y * share, from.z + motion.z * share);
        };
        if (free(along(1.0f))) {
            setPosition(along(1.0f));
            continue;
        }

        // up to what it meets
        float reached = 0.0f;
        float blocked = 1.0f;
        for (int32_t halving = 0; halving < CONTACT_STEPS; ++halving) {
            const float middle = (reached + blocked) * 0.5f;
            (free(along(middle)) ? reached : blocked) = middle;
        }
        setPosition(along(reached));
        if (!inWater) {
            mInGround = true;
            setMotion(Vector3f(0.0f, 0.0f, 0.0f));
            return;
        }
        // under water it stops at a wall and still rises
        const Vector3f met = getPosition();
        Vector3f away = met;
        if (!free(Vector3f(from.x + motion.x, met.y, met.z)))
            away.x -= std::copysign(HALF_WIDTH, motion.x);
        if (!free(Vector3f(met.x, met.y, from.z + motion.z)))
            away.z -= std::copysign(HALF_WIDTH, motion.z);
        if (free(away))
            setPosition(away);
        motion.x = motion.z = 0.0f;
        if (motion.y < 0.0f)
            motion.y = 0.0f;
    }

    const float flightDrag = inWater ? FLIGHT_WATER_DRAG : FLIGHT_AIR_DRAG;
    setMotion(Vector3f(motion.x * flightDrag, motion.y * flightDrag - FLIGHT_GRAVITY, motion.z * flightDrag));
}

void FishingHookActor::_tryHookActor(ServerNetworkHandler &owner, const Vector3f &from, const Vector3f &to) {
    const Vector3f way(to.x - from.x, to.y - from.y, to.z - from.z);
    for (const int64_t metId: owner._actorsOnWay(*this, from, way, HIT_GROW)) {
        Actor *met = owner.getEntity(metId);
        auto *player = dynamic_cast<ServerPlayer *>(met);
        auto *actor = dynamic_cast<ServerActor *>(met);
        if (player == nullptr && (actor == nullptr || !actor->isFishable()))
            continue;

        _setHooked(owner, metId);
        // the hook takes no health, but it pushes and angers what it catches
        const ActorDamageSource source = owner.projectileHitSource(*this, *met, HOOK_DEATH_KEY, to);
        if (player != nullptr)
            owner.hurt(*player, 0.0f, source);
        else
            owner.damageActor(*actor, 0.0f, source, 0);
        return;
    }
}

void FishingHookActor::_setHooked(ServerNetworkHandler &owner, int64_t uniqueId) {
    mHookedUniqueId = uniqueId;

    EntityDataEntry entry;
    entry.mId = ActorFlags::TARGET_DATA_ID;
    entry.mFormat = EntityDataFormat::Long;
    entry.mLongValue = uniqueId;

    EntityDataMap metadata;
    metadata.mEntries.push_back(entry);
    owner.sendActorMetadata(*this, metadata);
}

void FishingHookActor::_sendFishData(ServerNetworkHandler &owner, float x, float z, const float *angle) {
    EntityDataMap metadata;
    const int32_t ids[] = {FISH_X_DATA_ID, FISH_Z_DATA_ID, FISH_ANGLE_DATA_ID};
    const float values[] = {x, z, angle == nullptr ? 0.0f : *angle};
    const size_t count = angle == nullptr ? 2 : 3;
    for (size_t index = 0; index < count; ++index) {
        EntityDataEntry entry;
        entry.mId = ids[index];
        entry.mFormat = EntityDataFormat::Float;
        entry.mFloatValue = values[index];
        metadata.mEntries.push_back(entry);
    }
    owner.sendActorMetadata(*this, metadata);
}

int32_t FishingHookActor::_catchRate(Level &level) const {
    const Vector3f &position = getPosition();
    const int32_t x = (int32_t) std::floor(position.x);
    const int32_t z = (int32_t) std::floor(position.z);
    const int32_t above = (int32_t) std::floor(position.y) + 1;
    const bool exposed = above >= level.getHeightAt(x, z);

    int32_t rate = 1;
    if (randomFloat() < RAIN_BONUS_CHANCE && level.isRaining() && exposed)
        rate++;
    if (randomFloat() < COVERED_PENALTY_CHANCE && !exposed)
        rate--;
    return rate;
}

void FishingHookActor::_tickCatching(ServerNetworkHandler &owner, Level &level, const ServerPlayer &angler) {
    if (mNibble > 0) {
        mNibble--;
        if (mNibble == 0)
            mTimeUntilHooked = 0;

        Vector3f motion = getMotion();
        motion.y += randomFloat() * randomFloat() * randomFloat() * NIBBLE_JOLT;
        setMotion(motion);
        return;
    }

    const int32_t rate = _catchRate(level);
    const Vector3f &position = getPosition();

    if (mTimeUntilHooked > 0) {
        mTimeUntilHooked -= rate;
        if (mTimeUntilHooked <= 0) {
            mNibble = randomInt(BITE_WINDOW_RANGE) + BITE_WINDOW_BASE;
            owner.broadcastActorEvent(*this, FISH_HOOK_HOOK);
            return;
        }

        mFishAngle += randomGaussian() * FISH_ANGLE_DRIFT;
        const float offsetX = std::sin(mFishAngle) * (float) mTimeUntilHooked * FISH_OFFSET_SCALE;
        const float offsetZ = std::cos(mFishAngle) * (float) mTimeUntilHooked * FISH_OFFSET_SCALE;
        const float angleDegrees = mFishAngle * RADIANS_TO_DEGREES;
        _sendFishData(owner, offsetX, offsetZ, &angleDegrees);

        if (level.getLiquidInfo((int32_t) std::floor(position.x + offsetX), (int32_t) std::floor(position.y),
                                (int32_t) std::floor(position.z + offsetZ))
                    .water)
            owner.broadcastActorEvent(*this, FISH_HOOK_BUBBLE);
        return;
    }

    if (mTimeUntilLured <= 0) {
        _startLuring(owner, angler);
        return;
    }

    mTimeUntilLured -= rate;

    float teaseChance = TEASE_CHANCE_BASE;
    if (mTimeUntilLured < 20)
        teaseChance += (float) (20 - mTimeUntilLured) * 0.05f;
    else if (mTimeUntilLured < 40)
        teaseChance += (float) (40 - mTimeUntilLured) * 0.02f;
    else if (mTimeUntilLured < 60)
        teaseChance += (float) (60 - mTimeUntilLured) * 0.01f;

    if (randomFloat() < teaseChance) {
        const float angle = randomFloat() * FISH_ANGLE_RANGE;
        const float distance = randomFloat() * TEASE_DISTANCE_RANGE + TEASE_DISTANCE_BASE;
        // absolute tease position here, unlike the hook-relative offset while approaching
        _sendFishData(owner, position.x + distance * std::sin(angle) * FISH_OFFSET_SCALE,
                      position.z + distance * std::cos(angle) * FISH_OFFSET_SCALE, nullptr);
        owner.broadcastActorEvent(*this, FISH_HOOK_TEASE);
    }

    if (mTimeUntilLured <= 0) {
        mFishAngle = randomFloat() * FISH_ANGLE_RANGE;
        mTimeUntilHooked = randomInt(APPROACH_RANGE) + APPROACH_BASE;
    }
}

void FishingHookActor::_startLuring(ServerNetworkHandler &owner, const ServerPlayer &angler) {
    const int32_t lure = ItemEnchantments::getLevel(angler.getInventory().getItemInHand(), EnchantmentIds::LURE);
    int32_t seconds = randomInt(LURE_RANGE_SECONDS) + LURE_BASE_SECONDS - LURE_SECONDS_PER_LEVEL * lure;

    const Vector3f &position = getPosition();
    for (auto &entry: owner.getActorMap()) {
        const ServerActor &candidate = *entry.second;
        if (!candidate.isAlive() || !candidate.sharesLevelWith(*this) || !isWaterAnimal(candidate.getTypeId()))
            continue;

        const Vector3f &other = candidate.getPosition();
        if (std::fabs(other.x - position.x) <= SCHOOL_RADIUS && std::fabs(other.y - position.y) <= SCHOOL_RADIUS
            && std::fabs(other.z - position.z) <= SCHOOL_RADIUS) {
            seconds = (int32_t) std::floor((float) seconds * SCHOOL_SPEEDUP);
            break;
        }
    }

    mTimeUntilLured = std::max(1, seconds) * TICKS_PER_SECOND;
}

int32_t FishingHookActor::retrieve(ServerNetworkHandler &owner, ServerPlayer &angler) {
    if (mExpired)
        return 0;

    int32_t durability = 0;
    if (mHookedUniqueId != 0) {
        Actor *hooked = RideSystem::resolve(owner, mHookedUniqueId);
        if (hooked != nullptr && hooked->isAlive() && hooked->sharesLevelWith(*this)
            && _allowReel(owner, angler, hooked)) {
            if (hooked->isRiding())
                RideSystem::dismount(owner, *hooked, false);
            else
                _pullTowards(owner, *hooked, angler);
            durability = DURABILITY_ACTOR;
        }
    } else if (mNibble > 0 && _allowReel(owner, angler, nullptr)) {
        _catch(owner, angler);
        durability = DURABILITY_FISH;
    }

    if (mInGround)
        durability = DURABILITY_IN_GROUND;

    mExpired = true;
    return durability;
}

bool FishingHookActor::_allowReel(ServerNetworkHandler &owner, ServerPlayer &angler, Actor *hooked) {
    EventSignal<PlayerFishBeforeEvent> &fish = owner.getEventBus().before().mPlayerFish;
    if (!fish.hasSubscribers())
        return true;

    PlayerFishBeforeEvent event(angler, *this, hooked);
    fish.emit(event);
    return !event.isCancelled();
}

void FishingHookActor::_catch(ServerNetworkHandler &owner, ServerPlayer &angler) {
    Level &level = owner.getLevelFor(*this);
    // copies: each drop fires spawn events, which can move the hook or the angler to another world
    const Vector3f position = getPosition();
    const int32_t x = (int32_t) std::floor(position.x);
    const int32_t y = (int32_t) std::floor(position.y);
    const int32_t z = (int32_t) std::floor(position.z);
    LevelChunk *chunk = level.peekChunkPtr(x >> 4, z >> 4);
    const bool jungle = chunk != nullptr
                        && BiomeChunkGenDataRegistry::hasTag((int32_t) chunk->getBiomeAt(x & 15, y, z & 15),
                                                             JUNGLE_TAG);
    const LootTable *table = LootTableRegistry::getInstance().get(jungle ? JUNGLE_FISHING_LOOT : FISHING_LOOT);
    if (table == nullptr)
        return;

    LootContext context(hookRandom());
    context.mDifficulty = (int32_t) owner.getProperties().getDifficulty();
    context.mLuck = (float) ItemEnchantments::getLevel(angler.getInventory().getItemInHand(),
                                                       EnchantmentIds::LUCK_OF_THE_SEA);

    const Vector3f target = angler.getPosition();
    const float dx = (target.x - position.x) * PULL_STRENGTH;
    const float dy = (target.y + 1.0f - position.y) * PULL_STRENGTH;
    const float dz = (target.z - position.z) * PULL_STRENGTH;
    const Vector3f motion(dx, dy + std::sqrt(std::sqrt(dx * dx + dy * dy + dz * dz)) * PULL_LIFT, dz);

    for (const LootDrop &drop: table->roll(context)) {
        const ItemStack stack = LootItems::toItemStack(owner, drop);
        if (!stack.isAir())
            owner.dropItem(level, position, stack, motion, ItemActorHandler::DROP_PICKUP_DELAY);
    }

    owner.spawnExperienceOrbs(level, target, randomInt(EXPERIENCE_RANGE) + 1);
}

void FishingHookActor::_pullTowards(ServerNetworkHandler &owner, Actor &target, const ServerPlayer &angler) const {
    const Vector3f &from = target.getPosition();
    const Vector3f &to = angler.getPosition();
    const float dx = (to.x - from.x) * PULL_STRENGTH;
    const float dy = (to.y + 1.0f - from.y) * PULL_STRENGTH;
    const float dz = (to.z - from.z) * PULL_STRENGTH;

    target.setMotion(Vector3f(dx, dy + std::sqrt(std::sqrt(dx * dx + dy * dy + dz * dz)) * PULL_LIFT, dz));
    owner.sendActorMotion(target);
}
