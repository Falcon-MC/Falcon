#include <cstring>
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Definition/ServerAnimations.h"
#include "World/Actor/Definition/EntityEvents.h"

#include <chrono>
#include "Network/ServerNetworkHandler.h"
#include "Network/ServerNetworkHandlerState.h"
#include "World/Level/Explosion.h"
#include "World/Level/LevelSoundEventIds.h"
#include "World/Level/Vibration/GameEvent.h"
#include "World/Level/Block/Systems/DetectorSystem.h"
#include "World/Actor/Misc/FallingBlock.h"
#include "World/Actor/Misc/LightningBoltActor.h"
#include "World/Actor/Misc/PrimedTntActor.h"
#include "World/Actor/Misc/TntTickLimit.h"

#include "World/Actor/Definition/KnockbackRules.h"
#include "World/Actor/ActorClassRegistry.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/DynamicPropertyStore.h"
#include "World/Actor/ActorClassRegistry.h"
#include "World/Actor/AI/Goal/GoalSelector.h"
#include "World/Actor/Component/ActorOwnerComponent.h"
#include "World/Actor/Component/ActorRegistryLifetime.h"
#include "World/Actor/Component/GoalSelectorComponent.h"
#include "World/Actor/Component/MoveControlComponent.h"
#include "World/Actor/Mob/Component/PostMoveMobAiRequestComponent.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Component/ActorKindComponents.h"
#include "World/Actor/Mob/Component/MobShooter.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "World/Actor/Movement/BandwidthOptimization.h"
#include "World/Actor/Component/PushActorsRequestComponent.h"
#include "World/Actor/Component/PushedByComponent.h"
#include "World/Actor/RideSystem.h"
#include "World/Actor/ServerActor.h"
#include "World/Actor/Misc/PaintingActor.h"
#include "World/Level/Block/BlockClip.h"
#include "World/Level/Block/BlockShape.h"
#include "World/Level/Block/Components/PlacementOrientation.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "Server/Commands/ExecuteCommandOrigin.h"
#include "Server/Commands/ServerCommandOrigin.h"
#include "World/Actor/FreezingSystem.h"
#include "Core/Debug/BedrockLog.h"
#include "Core/Math/MathConstants.h"
#include "Protocol/Packets/AddActorPacket.h"
#include "Protocol/Packets/AnimateEntityPacket.h"
#include "Protocol/Packets/MoveActorAbsolutePacket.h"
#include "Protocol/Packets/MoveActorDeltaPacket.h"
#include "Protocol/Packets/PlaySoundPacket.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "Protocol/Packets/LevelEventPacket.h"
#include "Protocol/Packets/RemoveActorPacket.h"
#include "Protocol/Packets/SetActorDataPacket.h"
#include "Protocol/Packets/UpdateAttributesPacket.h"
#include "Protocol/Packets/SetActorMotionPacket.h"
#include "Protocol/Packets/ActorEventPacket.h"
#include "Protocol/Packets/SpawnParticleEffectPacket.h"
#include "Protocol/Packets/CameraInstructionPacket.h"
#include "Protocol/Packets/MobEffectPacket.h"
#include "Protocol/Packets/PlayerStartItemCooldownPacket.h"
#include "Protocol/Packets/SetPlayerGameTypePacket.h"
#include "Protocol/Packets/TakeItemActorPacket.h"
#include "Protocol/Packets/SetTitlePacket.h"
#include "Protocol/Packets/TextPacket.h"
#include "World/Item/Item.h"
#include "World/Item/ItemData.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Item/EnchantmentData.h"
#include "World/Level/Block/Systems/BlockContactSystem.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Actor/Projectile/ProjectileActor.h"
#include "World/Level/Block/LiquidView.h"
#include "World/Item/FireworkRocketItem.h"
#include "World/Item/PotionEffects.h"
#include "World/Item/StringToItemParser.h"
#include "World/Actor/Player/ExperienceValues.h"
#include "Protocol/Types/StartGameTypes.h"

#include <random>
#include "Network/Handler/BlockActionHandler.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Scripting/Content/CustomContentRegistry.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <algorithm>
#include <array>
#include "Network/Handler/ChunkStreamHandler.h"
#include "World/Actor/Movement/MovementConstants.h"

#include <cmath>
#include <stdexcept>
#include <limits>
#include <optional>
#include <utility>

namespace {
    const char *const UNDEAD_FAMILY = "undead";

    MobEffectInstance potionEffectInstance(const PotionEffect &effect, float durationScale) {
        MobEffectInstance instance;
        instance.mId = effect.mId;
        instance.mDuration = std::max(1, (int32_t) ((float) effect.mDuration * durationScale));
        instance.mAmplifier = effect.mAmplifier;
        instance.mParticles = true;
        return instance;
    }

    // a potion gives no effect of a second or less
    const int32_t SHORTEST_POTION_EFFECT = 21;

    // health healed or taken at once, doubled by each level
    float instantAmount(int32_t base, int32_t amplifier, float scale) {
        return std::floor((float) (base << amplifier) * scale + 0.5f);
    }

    const int32_t ACTOR_DATA_SCALE = 38;
    // the ticks a client slides an actor over when a move does not ask for more
    const int64_t CLIENT_MOVE_TICKS = 3;
    const float FIREWORK_HORIZONTAL_ACCELERATION = 1.15f;
    const float FIREWORK_VERTICAL_ACCELERATION = 0.04f;
    const float ACTOR_SUFFOCATION_DAMAGE = 2.0f;
    const int32_t LINGERING_CLOUD_APPLY_INTERVAL = 10;
    const float LINGERING_CLOUD_MIN_RADIUS = 0.5f;
    const float LINGERING_CLOUD_DURATION_SHARE = 0.25f;
    const float LINGERING_CLOUD_INSTANT_SHARE = 0.5f;
    const int32_t EXPERIENCE_ORB_PICKUP_DELAY = 10;

    // the ender dragon, the creaking of a heart, arrows, fireballs, fishing hooks
    bool isDimensionBound(const ServerActor &actor) {
        const char *const DIMENSION_BOUND = "minecraft:dimension_bound";
        if (const auto *mob = dynamic_cast<const MobActor *>(&actor))
            return mob->getComponent(DIMENSION_BOUND) != nullptr;

        const json::Value *definition = EntityDefinitions::find(actor.getTypeId());
        const json::Value *components = definition == nullptr ? nullptr : definition->get("components");
        return components != nullptr && components->get(DIMENSION_BOUND) != nullptr;
    }

    Vector3f breathingPointOf(const MobActor &mob) {
        const Vector3f &feet = mob.getPosition();
        return Vector3f(feet.x, feet.y + mob.getOffsets().mBreathing.y, feet.z);
    }

    EntityProperties buildActorProperties(ServerActor &actor) {
        const std::vector<ActorPropertyDescription> *schema = actor.getPropertySchema();
        return schema == nullptr ? EntityProperties() : actor.getPropertyValues().toNetwork(*schema);
    }
}

ServerActor *ServerNetworkHandler::spawnActor(Level &level, const std::string &identifier, Vector3f position,
                                              const std::function<void(ServerActor &)> &configure,
                                              const std::string &spawnEvent) {
    // taken first: configure may spawn another actor
    const bool spawned = mSpawnCause == nullptr;
    const char *cause = spawned ? "Spawned" : mSpawnCause;
    mSpawnCause = nullptr;
    const uint64_t runtimeId = allocateRuntimeId();

    // a summoned tnt is primed like one lit from a block
    std::unique_ptr<ServerActor> actor = identifier == PrimedTntActor::IDENTIFIER
                                                 ? std::unique_ptr<ServerActor>(new PrimedTntActor(
                                                           runtimeId, PrimedTntActor::DEFAULT_FUSE))
                                                 : ActorClassRegistry::create(runtimeId, identifier);
    actor->setUniqueId(allocateActorUniqueId());
    actor->getAttributes() = actor->createDefaultAttributes();
    actor->initializeAttributes();
    actor->moveToLevel(level);
    actor->setPosition(position);
    actor->resetFallDistance();

    MobActor *mob = dynamic_cast<MobActor *>(actor.get());
    if (mob != nullptr) {
        mob->finalizeSpawn();
        if (!spawnEvent.empty())
            mob->setSpawnEvent(spawnEvent);
    }

    // before configure: a projectile's callback reads its pack definition to aim it
    const CustomActorDefinition *definition = CustomContentRegistry::getInstance().getActorDefinition(identifier);
    if (definition != nullptr) {
        actor->setDefinition(definition);
        actor->setProjectile(definition->mIsProjectile);
    }

    if (configure)
        configure(*actor);

    // an identifier carrying its own spawn event makes the cause Event
    if (spawned && (!spawnEvent.empty() || (mob != nullptr && !mob->getSpawnEvent().empty())))
        cause = "Event";

    if (mob != nullptr)
        mob->applyDefaults(mProperties.getDifficulty());

    if (mob != nullptr && mProperties.getDifficulty() == Difficulty::Peaceful && mob->shouldRemoveInPeaceful())
        return nullptr;

    actor->initializeProperties();

    EventSignal<ActorSpawnBeforeEvent> &spawn = mEventBus.before().mActorSpawn;
    if (spawn.hasSubscribers()) {
        ActorSpawnBeforeEvent event(level, *actor);
        spawn.emit(event);
        if (event.isCancelled())
            return nullptr;
    }

    ServerActor *result = _registerActor(std::move(actor));

    broadcastActorSpawn(*result);
    if (mob != nullptr) {
        mob->upgradeDefinition(*this, false);
        if (definition != nullptr && !spawnEvent.empty() && ActorClassRegistry::getPrototype(identifier) == nullptr)
            mob->startDefinition(*this);
    } else if (!spawnEvent.empty()) {
        EntityEvents::fire(*this, *result, spawnEvent);
    }
    auto *bolt = mob == nullptr ? dynamic_cast<LightningBoltActor *>(result) : nullptr;
    const int64_t id = result->getUniqueId();
    mScriptEngine.onEntitySpawn(*result, cause);
    if (!bolt)
        return result;
    if (getActor(id) == bolt)
        bolt->strike(*this);
    return getActor(id);
}

ServerActor *ServerNetworkHandler::spawnBabyActor(Level &level, const std::string &identifier, Vector3f position,
                                                  float scale) {
    mSpawnCause = "Born";
    ServerActor *baby = spawnActor(level, identifier, position);
    if (baby == nullptr)
        return nullptr;

    if (MobActor *mob = dynamic_cast<MobActor *>(baby))
        mob->markBorn();

    baby->getFlags().set(ActorFlag::Baby, true);
    syncActorFlags(*baby);
    // until its first event gives it the scale of its definition
    syncActorScale(*baby, scale);
    return baby;
}

FallingBlock *ServerNetworkHandler::spawnFallingBlock(Level &level, const BlockState &state, Vector3f position) {
    const uint64_t runtimeId = allocateRuntimeId();

    std::unique_ptr<FallingBlock> actor(new FallingBlock(runtimeId, state));
    actor->getAttributes() = ActorAttributes::createActorDefaults();
    actor->moveToLevel(level);
    actor->setPosition(position);
    actor->setHighestPosition(position.y);

    FallingBlock *result = actor.get();
    _registerActor(std::move(actor));

    broadcastActorSpawn(*result);
    mScriptEngine.onEntitySpawn(*result);
    return result;
}

PrimedTntActor *ServerNetworkHandler::spawnPrimedTnt(Level &level, Vector3f position, Vector3f motion,
                                                     int32_t fuse, bool allowUnderwater) {
    const uint64_t runtimeId = allocateRuntimeId();

    std::unique_ptr<PrimedTntActor> actor(new PrimedTntActor(runtimeId, fuse));
    actor->getAttributes() = ActorAttributes::createActorDefaults();
    actor->moveToLevel(level);
    actor->setPosition(position);
    actor->setMotion(motion);
    actor->setAllowUnderwater(allowUnderwater);

    PrimedTntActor *result = actor.get();
    _registerActor(std::move(actor));

    broadcastActorSpawn(*result);
    mScriptEngine.onEntitySpawn(*result);
    return result;
}

void ServerNetworkHandler::spawnExperienceOrbs(Level &level, Vector3f position, int amount) {
    if (amount <= 0)
        return;
    if (mDropCapture != nullptr) {
        mDropCapture->mExperience += amount;
        return;
    }

    static std::mt19937 orbRandom(0x1F123BB5u);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);

    for (int value: ExperienceValues::splitIntoOrbSizes(amount)) {
        ServerActor *orb = spawnActor(level, "minecraft:xp_orb", position);
        if (orb == nullptr)
            continue;

        orb->setExperienceValue(value);
        orb->setPickupDelay(EXPERIENCE_ORB_PICKUP_DELAY);
        orb->setMotion(Vector3f((unit(orbRandom) * 0.2f - 0.1f) * 2.0f, unit(orbRandom) * 0.4f,
                                (unit(orbRandom) * 0.2f - 0.1f) * 2.0f));
    }
}

ServerActor *ServerNetworkHandler::getActor(int64_t uniqueId) {
    auto it = mActors.find(uniqueId);
    return it == mActors.end() ? nullptr : it->second.get();
}

ServerActor *ServerNetworkHandler::getActorByRuntimeId(uint64_t runtimeId) {
    auto it = mActorUniqueIdsByRuntimeId.find(runtimeId);
    return it == mActorUniqueIdsByRuntimeId.end() ? nullptr : getActor(it->second);
}

Actor *ServerNetworkHandler::getEntity(int64_t uniqueId) {
    if (ServerActor *actor = getActor(uniqueId))
        return actor;
    for (auto &entry: mPlayers) {
        if (entry.second.getUniqueId() == uniqueId)
            return &entry.second;
    }
    return nullptr;
}

ItemActor *ServerNetworkHandler::getItemEntity(int64_t uniqueId) {
    for (const std::unique_ptr<ItemActor> &item: mItemEntities) {
        if (item->getUniqueId() == uniqueId && !item->isRemoved())
            return item.get();
    }
    return nullptr;
}

ItemActor *ServerNetworkHandler::getItemEntityByRuntimeId(uint64_t runtimeId) {
    for (const std::unique_ptr<ItemActor> &item: mItemEntities) {
        if (item->getRuntimeId() == runtimeId && !item->isRemoved())
            return item.get();
    }
    return nullptr;
}

int64_t ServerNetworkHandler::allocateActorUniqueId() {
    int64_t uniqueId;
    do
        uniqueId = (int64_t) (((uint64_t) getLevel().getWorldStartCount() << 32) | ++mActorUniqueIdCounter);
    while (isPlayerUniqueId(uniqueId));
    return uniqueId;
}

bool ServerNetworkHandler::isPlayerUniqueId(int64_t uniqueId) const {
    for (const auto &entry: mPlayers) {
        if (entry.second.getUniqueId() == uniqueId)
            return true;
    }
    return false;
}

ServerActor *ServerNetworkHandler::_registerActor(std::unique_ptr<ServerActor> actor) {
    if (!actor->hasAssignedUniqueId() || mActors.count(actor->getUniqueId()) != 0
        || isPlayerUniqueId(actor->getUniqueId()))
        actor->setUniqueId(allocateActorUniqueId());

    ServerActor *result = actor.get();
    result->markFlagsSynced();
    result->getAttributes().takeChanged();
    result->keepPreviousPosition();
    mActorUniqueIdsByRuntimeId[result->getRuntimeId()] = result->getUniqueId();
    mActors[result->getUniqueId()] = std::move(actor);
    mActorIndexDirty = true;
    ++mActorSetSerial;
    if (mJoinedTracked)
        mActorChanges.push_back(ActorChange{result, result->getPosition(), true});
    if (!result->getPendingPassengers().empty())
        mVehiclesWithPendingPassengers.insert(result->getUniqueId());
    return result;
}

void ServerNetworkHandler::_unregisterActor(int64_t uniqueId, ActorRemoval reason) {
    ServerActor *actor = getActor(uniqueId);
    if (actor == nullptr || !mRemovingActors.insert(uniqueId).second)
        return;

    struct RemovalGuard {
        std::unordered_set<int64_t> &mRemoving;
        int64_t mId;
        ~RemovalGuard() { mRemoving.erase(mId); }
    } guard{mRemovingActors, uniqueId};

    if (reason != ActorRemoval::WorldClosing)
        notifyEntityRemoving(*actor);
    if (reason == ActorRemoval::Removed) {
        RideSystem::ejectAll(*this, *actor);
        if (actor->isRiding())
            RideSystem::dismount(*this, *actor, false);
    }

    broadcastActorRemove(*actor);
    if (reason == ActorRemoval::Removed)
        getLevelFor(*actor).eraseEntity(uniqueId);

    auto it = mActors.find(uniqueId);
    if (mJoinedTracked)
        mActorChanges.push_back(ActorChange{it->second.get(), it->second->getPosition(), false});
    mVehiclesWithPendingPassengers.erase(uniqueId);
    ServerAnimations::forget(it->second->getRuntimeId());
    mActorUniqueIdsByRuntimeId.erase(it->second->getRuntimeId());
    // a walk may be running over the index: the slot goes null, erasing it would shift the walk's vector
    ServerActor *removed = it->second.get();
    std::replace(mCollidableActors.begin(), mCollidableActors.end(), removed, (ServerActor *) nullptr);
    if (mActorIndexWalks > 0) {
        for (auto &bucket: mActorIndex)
            std::replace(bucket.second.begin(), bucket.second.end(), removed, (ServerActor *) nullptr);
    }
    std::unique_ptr<ServerActor> entity = std::move(it->second);
    mActors.erase(it);
    mActorIndexDirty = true;
    ++mActorSetSerial;
    ++mActorIndexSerial;
    if (reason != ActorRemoval::WorldClosing)
        mScriptEngine.onEntityRemove(*entity);
}

void ServerNetworkHandler::_refreshActorIndex() {
    if (!mActorIndexDirty)
        return;

    mActorIndexDirty = false;
    ++mActorIndexSerial;
    // buckets cleared, not freed: no reallocation per tick; empty ones dropped
    for (auto it = mActorIndex.begin(); it != mActorIndex.end();) {
        if (it->second.empty()) {
            it = mActorIndex.erase(it);
            continue;
        }
        it->second.clear();
        ++it;
    }

    mActorIndexWidestBox = 0.0f;
    mCollidableActors.clear();
    for (auto &entry: mActors) {
        ServerActor *actor = entry.second.get();
        if (actor->getFlags().get(ActorFlag::Collidable))
            mCollidableActors.push_back(actor);
        const Vector3f position = actor->getPosition();
        const int32_t chunkX = (int32_t) std::floor(position.x) >> 4;
        const int32_t chunkZ = (int32_t) std::floor(position.z) >> 4;
        const int64_t key = _actorIndexKey(chunkX, chunkZ);
        auto &bucket = mActorIndex[key];
        actor->mActorIndexTracked = true;
        actor->mActorIndexKey = key;
        actor->mActorIndexSlot = bucket.size();
        bucket.push_back(actor);
        mActorIndexWidestBox = std::max(mActorIndexWidestBox, actor->getSize().mWidth * 0.5f);
    }
}

void ServerNetworkHandler::_syncActorIndexEntry(ServerActor &actor) {
    if (mActorIndexDirty || mActorIndexWalks > 0)
        return;

    const Vector3f position = actor.getPosition();
    const int32_t chunkX = (int32_t) std::floor(position.x) >> 4;
    const int32_t chunkZ = (int32_t) std::floor(position.z) >> 4;
    const int64_t newKey = _actorIndexKey(chunkX, chunkZ);
    if (actor.mActorIndexTracked && actor.mActorIndexKey == newKey)
        return;

    if (actor.mActorIndexTracked) {
        const auto oldIt = mActorIndex.find(actor.mActorIndexKey);
        if (oldIt != mActorIndex.end()) {
            auto &oldBucket = oldIt->second;
            const size_t slot = actor.mActorIndexSlot;
            if (slot < oldBucket.size() && oldBucket[slot] == &actor) {
                ServerActor *moved = oldBucket.back();
                oldBucket[slot] = moved;
                if (moved != nullptr)
                    moved->mActorIndexSlot = slot;
                oldBucket.pop_back();
            } else {
                const auto found = std::find(oldBucket.begin(), oldBucket.end(), &actor);
                if (found != oldBucket.end()) {
                    const size_t idx = (size_t) (found - oldBucket.begin());
                    ServerActor *moved = oldBucket.back();
                    oldBucket[idx] = moved;
                    if (moved != nullptr)
                        moved->mActorIndexSlot = idx;
                    oldBucket.pop_back();
                }
            }
        }
    }

    auto &newBucket = mActorIndex[newKey];
    actor.mActorIndexTracked = true;
    actor.mActorIndexKey = newKey;
    actor.mActorIndexSlot = newBucket.size();
    newBucket.push_back(&actor);
    ++mActorIndexSerial;
}

void ServerNetworkHandler::_syncActorIndexPositions() {
    if (mActorIndexDirty) {
        _refreshActorIndex();
        return;
    }
    if (mActorIndexWalks > 0)
        return;
    // the flag and the size of an actor change after its spawn: a mob gets them on its first tick, or grows
    mActorIndexWidestBox = 0.0f;
    mCollidableActors.clear();
    for (auto &entry: mActors) {
        ServerActor &actor = *entry.second;
        _syncActorIndexEntry(actor);
        if (actor.getFlags().get(ActorFlag::Collidable))
            mCollidableActors.push_back(&actor);
        mActorIndexWidestBox = std::max(mActorIndexWidestBox, actor.getSize().mWidth * 0.5f);
    }
}

void ServerNetworkHandler::_resolvePendingRides() {
    std::vector<int64_t> resolved;

    for (const int64_t vehicleId: mVehiclesWithPendingPassengers) {
        ServerActor *vehicle = getActor(vehicleId);
        if (vehicle == nullptr) {
            resolved.push_back(vehicleId);
            continue;
        }

        std::vector<int64_t> &pending = vehicle->getPendingPassengers();
        for (auto it = pending.begin(); it != pending.end();) {
            ServerActor *passenger = getActor(*it);
            if (passenger == nullptr) {
                // a player already back came without this vehicle: it does not jump on it months later
                const auto *player = dynamic_cast<const ServerPlayer *>(RideSystem::resolve(*this, *it));
                if (player != nullptr && player->isSpawned() && !player->isWaitingForRide())
                    it = pending.erase(it);
                else
                    ++it;
                continue;
            }

            RideSystem::mount(*this, *passenger, *vehicle, false);
            it = pending.erase(it);
        }

        if (pending.empty())
            resolved.push_back(vehicleId);
    }

    for (const int64_t vehicleId: resolved)
        mVehiclesWithPendingPassengers.erase(vehicleId);
}

namespace {
    // the vehicle stayed on a running server: carried off or walked away, it is not the seat the player left
    const float RIDE_RESUME_REACH = 8.0f;

    bool canResumeRide(const ServerPlayer &player, const ServerActor &vehicle) {
        const Vector3f &from = player.getPosition();
        const Vector3f &to = vehicle.getPosition();
        const float dx = to.x - from.x;
        const float dy = to.y - from.y;
        const float dz = to.z - from.z;
        return !player.isDead() && !player.isRiding() && !vehicle.isDead() && !vehicle.isExpired()
               && player.sharesLevelWith(vehicle) && vehicle.getPassengers().size() < vehicle.getSeatCount()
               && dx * dx + dy * dy + dz * dz <= RIDE_RESUME_REACH * RIDE_RESUME_REACH;
    }
}

// a player who left while riding takes its seat again when it returns, or gives it up
void ServerNetworkHandler::_resumeRide(ServerPlayer &player) {
    player.tickRideWait();
    for (const int64_t vehicleId: mVehiclesWithPendingPassengers) {
        ServerActor *vehicle = getActor(vehicleId);
        if (vehicle == nullptr)
            continue;

        std::vector<int64_t> &pending = vehicle->getPendingPassengers();
        const auto seat = std::find(pending.begin(), pending.end(), player.getUniqueId());
        if (seat == pending.end())
            continue;

        const bool rides = canResumeRide(player, *vehicle);
        // the client ignores a link to an actor it was not sent yet
        const bool shown = player.getVisibleActors().contains(vehicle->getRuntimeId());
        if (rides && !shown && player.isWaitingForRide())
            return;

        player.stopRideWait();
        pending.erase(seat);
        if (pending.empty())
            mVehiclesWithPendingPassengers.erase(vehicleId);
        if (rides && shown)
            RideSystem::mount(*this, player, *vehicle, false);
        return;
    }
}

// the client draws a projectile along its rotation, the reverse of the shooter's (yaw = -yaw, pitch = -pitch);
// head yaw follows yaw, or the arrow keeps pointing its spawn way
void ServerNetworkHandler::faceMotion(ServerActor &actor, const Vector3f &motion) {
    const float horizontal = std::sqrt(motion.x * motion.x + motion.z * motion.z);
    if (horizontal < 1.0e-6f && std::fabs(motion.y) < 1.0e-6f)
        return;
    const float yaw = std::atan2(motion.x, motion.z) / MathConstants::DEGREES_TO_RADIANS_F;
    const float pitch = std::atan2(motion.y, horizontal) / MathConstants::DEGREES_TO_RADIANS_F;
    actor.setRotation(Vector3f(pitch, yaw, yaw));
}

namespace {
    // the direction normalized, a gaussian of 0.0075 per uncertainty unit on each axis, times the power
    Vector3f shotMotion(const Vector3f &direction, float uncertainty, float power) {
        static std::mt19937 generator{std::random_device{}()};
        std::normal_distribution<float> gaussian(0.0f, 1.0f);
        const float length = std::sqrt(direction.x * direction.x + direction.y * direction.y
                                       + direction.z * direction.z);
        Vector3f motion;
        if (length >= 0.001f)
            motion = Vector3f(direction.x / length, direction.y / length, direction.z / length);
        const float spread = 0.0075f * uncertainty;
        motion.x = (motion.x + gaussian(generator) * spread) * power;
        motion.y = (motion.y + gaussian(generator) * spread) * power;
        motion.z = (motion.z + gaussian(generator) * spread) * power;
        return motion;
    }
}

ServerActor *ServerNetworkHandler::spawnProjectile(ServerPlayer &player, const std::string &identifier,
                                                   float launchPower, float verticalOffset, const ItemStack *weapon,
                                                   float yawOffset) {
    Vector3f spawnPosition = player.getPosition();
    spawnPosition.y += player.getEyeHeight() + verticalOffset;

    float speed = 0.0f;
    // in the spawn packet: an arrow added at rotation 0 shows turning from there on the client
    ServerActor *projectile = spawnActor(getLevelFor(player), identifier, spawnPosition, [&](ServerActor &actor) {
        ProjectileComponent component;
        const bool defined = ProjectileComponent::findSpawned(*this, actor, player, component);
        if (defined)
            actor.getProjectileComponent().setSettings(component);
        else
            component = actor.getProjectileComponent();
        // no minecraft:projectile and no projectile class: nothing gives it a power, it stays put
        speed = defined || dynamic_cast<ProjectileActor *>(&actor) != nullptr ? component.mPower * launchPower : 0.0f;

        // the current game adds angle_offset to the pitch as is
        const Vector3f &rotation = player.getRotation();
        const float pitch = (rotation.x + component.mAngleOffset) * MathConstants::DEGREES_TO_RADIANS_F;
        // a turn about the vertical axis, as multishot's side shots: their facing is in the spawn packet too
        const float yaw = (rotation.y + yawOffset) * MathConstants::DEGREES_TO_RADIANS_F;
        const Vector3f direction(-std::sin(yaw) * std::cos(pitch), -std::sin(pitch), std::cos(yaw) * std::cos(pitch));
        const float uncertainty = MobShooter::uncertainty(component.mUncertaintyBase, component.mUncertaintyMultiplier,
                                                          (int32_t) getProperties().getDifficulty());
        actor.setMotion(shotMotion(direction, uncertainty, speed));
        faceMotion(actor, actor.getMotion());
    });
    if (projectile == nullptr)
        return nullptr;

    projectile->setProjectile(true);
    projectile->setOwnerUniqueId(player.getUniqueId());
    projectile->getProjectileData().mHitsOwner = true;
    projectile->getProjectileData().mLootingLevel = ItemEnchantments::getLevel(player.getInventory().getItemInHand(),
                                                                               EnchantmentIds::LOOTING);
    if (weapon != nullptr) {
        EventSignal<PlayerShootBowBeforeEvent> &shootBow = mEventBus.before().mPlayerShootBow;
        if (shootBow.hasSubscribers()) {
            const int64_t arrowId = projectile->getUniqueId();
            const uint64_t arrowRuntimeId = projectile->getRuntimeId();
            PlayerShootBowBeforeEvent event(player, *projectile, *weapon, speed);
            shootBow.emit(event);
            if (event.isCancelled()) {
                removeActor(arrowId);
                return nullptr;
            }
            projectile = getActorByRuntimeId(arrowRuntimeId);
            if (event.mReplacementRuntimeId) {
                const uint64_t replacementId = *event.mReplacementRuntimeId;
                auto *replacement = getActorByRuntimeId(replacementId);
                if (replacement != nullptr && replacement->sharesLevelWith(player)) {
                    if (replacementId != arrowRuntimeId)
                        removeActor(arrowId);
                    projectile = replacement;
                }
            }
            if (projectile == nullptr)
                return nullptr;
            projectile->setOwnerUniqueId(player.getUniqueId());
            const float force = event.mForce;
            const Vector3f current = projectile->getMotion();
            const float scale = speed > 0 ? force / speed : 0;
            projectile->setMotion(Vector3f(current.x * scale, current.y * scale, current.z * scale));
            faceMotion(*projectile, projectile->getMotion());
            broadcastActorMove(*projectile);
        }
    }
    return allowProjectileLaunch(*projectile, &player) ? projectile : nullptr;
}

// a projectile spawned without an owner, then shot along direction with uncertainty_base alone
ServerActor *ServerNetworkHandler::spawnDispensedProjectile(Level &level, const std::string &identifier,
                                                            const Vector3f &position, const Vector3f &direction,
                                                            const std::function<void(ServerActor &)> &configure) {
    // set before the spawn packet: a projectile added at rotation 0 shows turning from there on the client
    ServerActor *projectile = spawnActor(level, identifier, position, [&](ServerActor &actor) {
        if (configure)
            configure(actor);
        ProjectileComponent component;
        if (!ProjectileComponent::find(identifier, actor.getDefinition(), component))
            return;
        const Vector3f motion = shotMotion(direction, component.mUncertaintyBase, component.mPower);
        actor.setMotion(motion);
        faceMotion(actor, motion);
    });
    if (projectile == nullptr)
        return nullptr;

    projectile->setProjectile(true);
    return allowProjectileLaunch(*projectile, nullptr) ? projectile : nullptr;
}

bool ServerNetworkHandler::allowProjectileLaunch(ServerActor &projectile, Actor *shooter) {
    EventSignal<ProjectileLaunchBeforeEvent> &launch = mEventBus.before().mProjectileLaunch;
    if (launch.hasSubscribers()) {
        ProjectileLaunchBeforeEvent event(projectile, shooter);
        launch.emit(event);
        if (event.isCancelled()) {
            removeActor(projectile.getUniqueId());
            return false;
        }
    }

    // the game posts it as it shoots, the projectile itself the source, from the block it is in
    const Vector3f &at = projectile.getPosition();
    getLevelFor(projectile).postGameEvent(
            GameEvents::PROJECTILE_SHOOT,
            Vector3f(std::floor(at.x) + 0.5f, std::floor(at.y) + 0.5f, std::floor(at.z) + 0.5f), &projectile);
    return true;
}

ServerActor *ServerNetworkHandler::spawnAreaEffectCloud(Level &level, const Vector3f &position,
                                                        const AreaEffectCloudSettings &settings) {
    ServerActor *cloud = spawnActor(level, "minecraft:area_effect_cloud", position);
    if (cloud == nullptr)
        return nullptr;

    EntityDataMap metadata;

    EntityDataEntry radius;
    radius.mId = ACTOR_DATA_AREA_EFFECT_CLOUD_RADIUS;
    radius.mFormat = EntityDataFormat::Float;
    radius.mFloatValue = settings.mRadius;
    metadata.mEntries.push_back(radius);

    EntityDataEntry particle;
    particle.mId = ACTOR_DATA_AREA_EFFECT_CLOUD_PARTICLE_ID;
    particle.mFormat = EntityDataFormat::Int;
    particle.mIntValue = settings.mParticle;
    metadata.mEntries.push_back(particle);

    EntityDataEntry auxValue;
    auxValue.mId = ACTOR_DATA_POTION_AUX_VALUE;
    auxValue.mFormat = EntityDataFormat::Short;
    auxValue.mShortValue = (int16_t) settings.mPotionId;
    metadata.mEntries.push_back(auxValue);

    EntityDataEntry color;
    color.mId = ACTOR_DATA_POTION_COLOR;
    color.mFormat = EntityDataFormat::Int;
    color.mIntValue = settings.mColor.has_value() ? *settings.mColor : getPotionColor(settings.mPotionId);
    metadata.mEntries.push_back(color);

    EntityDataEntry width;
    width.mId = ACTOR_DATA_WIDTH;
    width.mFormat = EntityDataFormat::Float;
    width.mFloatValue = settings.mRadius;
    metadata.mEntries.push_back(width);

    EntityDataEntry height;
    height.mId = ACTOR_DATA_HEIGHT;
    height.mFormat = EntityDataFormat::Float;
    height.mFloatValue = 0.5f;
    metadata.mEntries.push_back(height);

    sendActorMetadata(*cloud, metadata);

    LingeringCloud state;
    state.mPotionId = settings.mPotionId;
    state.mAge = 0;
    state.mWaitTime = settings.mWaitTime;
    state.mDuration = settings.mDuration;
    state.mNextApply = 0;
    state.mReapplicationDelay = settings.mReapplicationDelay;
    state.mRadius = settings.mRadius;
    state.mRadiusPerTick = settings.mRadiusPerTick;
    state.mRadiusOnUse = settings.mRadiusOnUse;
    state.mPosition = position;
    state.mDimension = cloud->getDimension();
    state.mWorldId = cloud->getWorldId();
    state.mOwnerUniqueId = settings.mOwnerUniqueId;
    mLingeringClouds[cloud->getUniqueId()] = state;
    return cloud;
}

void ServerNetworkHandler::broadcastLevelEvent(Level &level, int32_t eventId, const Vector3f &position, int32_t data) {
    LevelEventPacket event;
    event.mEventId = eventId;
    event.mPosition = position;
    event.mData = data;
    BlockActionHandler::broadcastToViewers(*this, level, position, event);
}

void ServerNetworkHandler::applyPotionEffects(ServerPlayer &player, int32_t potionId, float durationScale,
                                              float instantScale) {
    for (const PotionEffect &effect: getPotionEffects(potionId)) {
        if (effect.mInstant) {
            if (effect.mId == MobEffectId::InstantHealth) {
                player.heal(instantAmount(4, effect.mAmplifier, instantScale));
            } else if (effect.mId == MobEffectId::InstantDamage) {
                hurt(player, instantAmount(6, effect.mAmplifier, instantScale),
                     ActorDamageSource::environment("death.attack.magic", player.getName()));
            }
            continue;
        }

        const MobEffectInstance instance = potionEffectInstance(effect, durationScale);
        if (instance.mDuration >= SHORTEST_POTION_EFFECT)
            player.addEffect(instance);
    }
}

void ServerNetworkHandler::applyPotionEffects(ServerActor &actor, int32_t potionId, float durationScale,
                                              float instantScale) {
    const MobActor *mob = dynamic_cast<const MobActor *>(&actor);
    const std::vector<std::string> families = mob == nullptr ? std::vector<std::string>() : mob->getFamilies();
    const bool undead = std::find(families.begin(), families.end(), UNDEAD_FAMILY) != families.end();

    for (const PotionEffect &effect: getPotionEffects(potionId)) {
        if (!effect.mInstant) {
            const MobEffectInstance instance = potionEffectInstance(effect, durationScale);
            if (instance.mDuration >= SHORTEST_POTION_EFFECT)
                actor.addEffect(instance);
            continue;
        }

        if (effect.mId != MobEffectId::InstantHealth && effect.mId != MobEffectId::InstantDamage)
            continue;

        if (!actor.canBeAffected(effect.mId))
            continue;

        if ((effect.mId == MobEffectId::InstantHealth) != undead) {
            actor.heal(instantAmount(4, effect.mAmplifier, instantScale));
            syncActorAttributes(actor);
        } else {
            damageActor(actor, instantAmount(6, effect.mAmplifier, instantScale),
                        ActorDamageSource::environment("death.attack.magic", actor.getName()));
        }
    }
}

void ServerNetworkHandler::_applyCloudEffects(ServerPlayer &player, const std::vector<MobEffectInstance> &effects) {
    for (const MobEffectInstance &effect: effects) {
        if (effect.mId == MobEffectId::InstantHealth) {
            player.heal(std::ldexp(4.0f, std::min(effect.mAmplifier, 30)));
        } else if (effect.mId == MobEffectId::InstantDamage) {
            hurt(player, std::ldexp(6.0f, std::min(effect.mAmplifier, 30)),
                 ActorDamageSource::environment("death.attack.magic", player.getName()));
        } else {
            player.addEffect(effect);
        }
    }
}

void ServerNetworkHandler::_applyCloudEffects(ServerActor &actor, const std::vector<MobEffectInstance> &effects) {
    const auto *mob = dynamic_cast<const MobActor *>(&actor);
    const auto families = mob != nullptr ? mob->getFamilies() : std::vector<std::string>();
    const bool undead = std::find(families.begin(), families.end(), UNDEAD_FAMILY) != families.end();
    for (const MobEffectInstance &effect: effects) {
        if (effect.mId != MobEffectId::InstantHealth && effect.mId != MobEffectId::InstantDamage) {
            actor.addEffect(effect);
        } else if (actor.canBeAffected(effect.mId)) {
            if ((effect.mId == MobEffectId::InstantHealth) != undead) {
                actor.heal(std::ldexp(4.0f, std::min(effect.mAmplifier, 30)));
                syncActorAttributes(actor);
            } else {
                damageActor(actor, std::ldexp(6.0f, std::min(effect.mAmplifier, 30)),
                            ActorDamageSource::environment("death.attack.magic", actor.getName()));
            }
        }
    }
}

void ServerNetworkHandler::removeActor(int64_t uniqueId) {
    _unregisterActor(uniqueId, ActorRemoval::Removed);
}

void ServerNetworkHandler::notifyEntityRemoving(Actor &actor) {
    mScriptEngine.beforeEntityRemove(actor);
    if (mEventBus.before().mActorRemove.hasSubscribers()) {
        ActorRemoveBeforeEvent event(actor);
        mEventBus.before().mActorRemove.emit(event);
    }
}

namespace {
    // an actor goes out with its chunk: one in a chunk this client has not received floats in the void; and only
    // chunks the server holds fully loaded hand out their actors
    bool showsActorsOf(const ServerPlayer &player, Level &level, int32_t chunkX, int32_t chunkZ) {
        return player.getSentChunks().count(ChunkStreamHandler::packChunk(chunkX, chunkZ)) != 0
               && level.isChunkPopulated(chunkX, chunkZ);
    }

    // showsColumn(chunkX, chunkZ) answers showsActorsOf for the player
    template<typename ShowsColumn>
    bool isActorInView(const ServerPlayer &player, const Actor &actor, const ShowsColumn &showsColumn) {
        if (!player.isSpawned() || !player.sharesLevelWith(actor))
            return false;

        const Vector3f position = actor.getPosition();
        return ChunkStreamHandler::isInActorRange(player.getPosition(), position)
               && showsColumn((int32_t) std::floor(position.x) >> 4, (int32_t) std::floor(position.z) >> 4);
    }
}

bool ServerNetworkHandler::canPlayerSeeActor(ServerPlayer &player, const Actor &actor) {
    if (!isActorInView(player, actor, [&](int32_t chunkX, int32_t chunkZ) {
            return showsActorsOf(player, getLevelFor(actor), chunkX, chunkZ);
        }))
        return false;

    // a plugin draws it itself: never in a visible set, so no spawn, move or data of Falcon's goes out for it
    const auto *drawn = dynamic_cast<const ServerActor *>(&actor);
    return drawn == nullptr || !drawn->isDrawnByPlugin();
}

void ServerNetworkHandler::_sendActorSpawn(ServerPlayer &player, ServerActor &actor) {
    if (const auto *painting = dynamic_cast<const PaintingActor *>(&actor)) {
        painting->sendPaintingSpawn(*this, player);
        return;
    }

    AddActorPacket packet;
    packet.mUniqueActorId = actor.getUniqueId();
    packet.mRuntimeActorId = (int64_t) actor.getRuntimeId();
    packet.mIdentifier = actor.getTypeId();
    packet.mPosition = actor.getPosition();
    packet.mPosition.y += actor.getBaseOffset();
    packet.mMotion = actor.getMotion();
    packet.mRotation = Vector2f(actor.getRotation().x, actor.getRotation().y);
    packet.mHeadRotation = actor.getRotation().z;
    packet.mBodyRotation = actor.getBodyRotation();
    packet.mProperties = buildActorProperties(actor);
    packet.mAttributes = actor.getAttributes().getAll();
    RideSystem::appendLinks(actor, packet.mActorLinks);
    actor.fillSpawnMetadata(packet.mMetadata);
    RideSystem::appendSeatData(*this, actor, packet.mMetadata);
    if (actor.getLimitedLifeTicks() > 0) {
        const int32_t ENTITY_DATA_LIFETIME_TICKS = 78;
        EntityDataEntry lifetime;
        lifetime.mId = ENTITY_DATA_LIFETIME_TICKS;
        lifetime.mFormat = EntityDataFormat::Int;
        lifetime.mIntValue = actor.getLimitedLifeTicks();
        packet.mMetadata.mEntries.push_back(lifetime);
    }

    if (!actor.getNameTag().empty()) {
        const int32_t ENTITY_DATA_NAME = 4;
        EntityDataEntry name;
        name.mId = ENTITY_DATA_NAME;
        name.mFormat = EntityDataFormat::String;
        name.mStringValue = actor.getNameTag();
        packet.mMetadata.mEntries.push_back(name);
    }

    const int64_t visibleEffects = actor.getVisibleEffectsData();
    if (visibleEffects != 0) {
        EntityDataEntry effects;
        effects.mId = ActorFlags::VISIBLE_MOB_EFFECTS_DATA_ID;
        effects.mFormat = EntityDataFormat::Long;
        effects.mLongValue = visibleEffects;
        packet.mMetadata.mEntries.push_back(effects);
    }

    mNetworkHandler->send(player.getNetworkIdentifier(), packet, mCodecContext);

    if (MobActor *mob = dynamic_cast<MobActor *>(&actor))
        mob->getEquipment().sendTo(*this, player, actor);
    else
        actor.sendEquipmentTo(*this, player);
}

void ServerNetworkHandler::_sendActorRemove(ServerPlayer &player, ServerActor &actor) {
    RemoveActorPacket packet;
    packet.mUniqueActorId = actor.getUniqueId();

    // the viewer is gone: drop its move-throttle entry before it leaks
    actor.getMovesSent().erase(player.getRuntimeId());
    mNetworkHandler->send(player.getNetworkIdentifier(), packet, mCodecContext);
}

std::vector<ServerPlayer *> ServerNetworkHandler::getVirtualContainerViewers(const VirtualContainer &container) {
    std::vector<ServerPlayer *> viewers;
    for (auto &entry: mPlayers) {
        if (entry.second.getInventoryManager().getVirtualContainer() == &container)
            viewers.push_back(&entry.second);
    }
    return viewers;
}

// the player stops seeing actors: drop it from every actor's viewer list before the set is cleared
void ServerNetworkHandler::_clearVisibleActors(ServerPlayer &player) {
    for (const uint64_t runtimeId: player.getVisibleActors()) {
        if (ServerActor *actor = getActorByRuntimeId(runtimeId))
            actor->removeViewer(&player);
    }
    player.getVisibleActors().clear();
}

void ServerNetworkHandler::broadcastActorSpawn(ServerActor &actor) {
    for (auto &entry: mPlayers) {
        ServerPlayer &player = entry.second;
        if (!canPlayerSeeActor(player, actor))
            continue;

        if (!player.getVisibleActors().insert(actor.getRuntimeId()).second)
            continue;

        actor.addViewer(&player);
        _sendActorSpawn(player, actor);
    }
}

void ServerNetworkHandler::updateActorVisibility() {
    // every offset the range table holds fits in this many chunks
    static const int32_t RANGE_CHUNKS = 4;
    static const int32_t WINDOW = 2 * RANGE_CHUNKS + 1;
    static std::vector<uint64_t> seenIds;

    _syncActorIndexPositions();
    ItemActorHandler::indexForViewers(*this);
    for (auto &entry: mPlayers) {
        ServerPlayer &player = entry.second;
        const bool refreshItems = ItemActorHandler::viewerNeedsRefresh(*this, player);
        if (!player.isSpawned()) {
            player.mActorView.mValid = false;
            continue;
        }

        const Vector3f position = player.getPosition();
        const int32_t centreX = (int32_t) std::floor(position.x) >> 4;
        const int32_t centreZ = (int32_t) std::floor(position.z) >> 4;
        const uint32_t worldId = player.getWorldId();
        const DimensionType dimension = player.getDimension();
        auto &view = player.mActorView;
        // each column around the player is looked up once, however many actors stand in it
        std::array<std::optional<bool>, WINDOW * WINDOW> columns;
        const auto showsColumn = [&](int32_t chunkX, int32_t chunkZ) {
            const int32_t x = chunkX - centreX + RANGE_CHUNKS;
            const int32_t z = chunkZ - centreZ + RANGE_CHUNKS;
            if (x < 0 || x >= WINDOW || z < 0 || z >= WINDOW)
                return showsActorsOf(player, getLevelFor(player), chunkX, chunkZ);
            std::optional<bool> &shown = columns[(size_t) (x * WINDOW + z)];
            if (!shown.has_value())
                shown = showsActorsOf(player, getLevelFor(player), chunkX, chunkZ);
            return *shown;
        };
        const auto sees = [&](const ServerActor &actor) {
            return !actor.isDrawnByPlugin() && isActorInView(player, actor, showsColumn);
        };

        std::unordered_set<uint64_t> &visible = player.getVisibleActors();
        // only these inputs decide canPlayerSeeActor: with all of them unchanged since the last
        // pass, neither hide nor show can flip any outcome (a plugin-drawn flip bumps the serial)
        const bool scanStale = !view.mValid || view.mWorld != worldId || view.mDimension != dimension
                               || view.mChunkX != centreX || view.mChunkZ != centreZ
                               || view.mIndexSerial != mActorIndexSerial
                               || view.mSentChunkCount != player.getSentChunks().size()
                               || view.mVisibleCount != visible.size();

        if (!scanStale && !refreshItems) {
            ItemActorHandler::updateChangedItemsForViewer(*this, player);
            continue;
        }

        const auto hideActorIfOutOfView = [&](ServerActor &actor) {
            // an autonomous actor stays known once sent, wherever it goes
            const bool kept = actor.isAutonomous() && player.sharesLevelWith(actor);
            if ((actor.isAlive() || actor.isDead()) && (kept || sees(actor)))
                return;
            visible.erase(actor.getRuntimeId());
            actor.removeViewer(&player);
            _sendActorRemove(player, actor);
        };

        if (!refreshItems && mActors.size() < visible.size()) {
            // a few regular actors should not force a scan of all visible dropped items
            for (const auto &actorEntry: mActors) {
                ServerActor &actor = *actorEntry.second;
                if (visible.contains(actor.getRuntimeId()))
                    hideActorIfOutOfView(actor);
            }
        } else if (refreshItems || !mActors.empty()) {
            // the ones seen, then the ones near: never every actor for every player
            seenIds.assign(visible.begin(), visible.end());
            for (const uint64_t runtimeId: seenIds) {
                ServerActor *actor = getActorByRuntimeId(runtimeId);
                if (actor != nullptr)
                    hideActorIfOutOfView(*actor);
                else if (refreshItems)
                    ItemActorHandler::hideIfOutOfView(*this, player, runtimeId);
            }
        }

        if (!refreshItems) {
            ItemActorHandler::updateChangedItemsForViewer(*this, player);
            if (mActorIndex.empty()) {
                player.mActorView.mValid = false;
                continue;
            }
        }

        for (int32_t chunkX = centreX - RANGE_CHUNKS; chunkX <= centreX + RANGE_CHUNKS; chunkX++) {
            for (int32_t chunkZ = centreZ - RANGE_CHUNKS; chunkZ <= centreZ + RANGE_CHUNKS; chunkZ++) {
                if (refreshItems)
                    ItemActorHandler::showColumnTo(*this, player, chunkX, chunkZ);

                const auto bucket = mActorIndex.find(_actorIndexKey(chunkX, chunkZ));
                if (bucket == mActorIndex.end())
                    continue;

                for (ServerActor *actor: bucket->second) {
                    if (actor == nullptr || !actor->isAlive() || visible.find(actor->getRuntimeId()) != visible.end()
                        || !sees(*actor))
                        continue;

                    visible.insert(actor->getRuntimeId());
                    actor->addViewer(&player);
                    _sendActorSpawn(player, *actor);
                }
            }
        }
        view.mWorld = worldId;
        view.mDimension = dimension;
        view.mChunkX = centreX;
        view.mChunkZ = centreZ;
        view.mIndexSerial = mActorIndexSerial;
        view.mVisibleCount = visible.size();
        view.mSentChunkCount = player.getSentChunks().size();
        view.mValid = true;
    }
}

void ServerNetworkHandler::invalidateActorVisibility() {
    ++mActorIndexSerial;
}

void ServerNetworkHandler::sendActorsTo(ServerPlayer &player) {
    _syncActorIndexPositions();
    // canPlayerSeeActor caps at the actor range: the index window only misses actors outside it
    forEachActorNear(player.getPosition(), 80.0f, [&](ServerActor &actor) {
        if (!actor.isAlive() || !canPlayerSeeActor(player, actor))
            return;

        if (!player.getVisibleActors().insert(actor.getRuntimeId()).second)
            return;

        actor.addViewer(&player);
        _sendActorSpawn(player, actor);
    });
}

void ServerNetworkHandler::broadcastActorRemove(ServerActor &actor) {
    for (auto &entry: mPlayers) {
        ServerPlayer &player = entry.second;
        if (player.getVisibleActors().erase(actor.getRuntimeId()) == 0)
            continue;

        actor.removeViewer(&player);
        _sendActorRemove(player, actor);
    }
}

void ServerNetworkHandler::changeActorDimension(Actor &actor, DimensionType dimension, const Vector3f &position) {
    changeActorLevel(actor, getWorldFor(actor).getLevel(dimension), position);
}

bool ServerNetworkHandler::changeActorLevel(Actor &actor, Level &destination, const Vector3f &position,
                                            DimensionChangeCause cause, const Vector3f *rotation) {
    // a turned-off Nether or End takes nobody in
    if (!getWorldOf(destination).hasLevel(destination.getDimensionType()))
        return false;

    if (ServerPlayer *player = dynamic_cast<ServerPlayer *>(&actor))
        return changePlayerLevel(*player, destination, position, cause, rotation);

    ServerActor *traveller = dynamic_cast<ServerActor *>(&actor);
    if (traveller == nullptr || isDimensionBound(*traveller))
        return false;

    // a copy: the caller can pass the actor's own position, which a world change moves
    const Vector3f arrival = position;
    if (traveller->isRiding())
        RideSystem::dismount(*this, *traveller, false);
    RideSystem::ejectAll(*this, *traveller);
    broadcastActorRemove(*traveller);
    traveller->moveToLevel(destination);
    traveller->setPosition(arrival);
    if (rotation != nullptr)
        traveller->setRotation(*rotation);
    traveller->keepPreviousPosition();
    traveller->setMotion(Vector3f(0.0f, 0.0f, 0.0f));
    traveller->resetFallDistance();
    detachActorIfUnloaded(*traveller, destination);
    return true;
}

bool ServerNetworkHandler::detachActorIfUnloaded(ServerActor &actor, Level &level) {
    const Vector3f &position = actor.getPosition();
    const int32_t chunkX = (int32_t) std::floor(position.x) >> 4;
    const int32_t chunkZ = (int32_t) std::floor(position.z) >> 4;
    const int64_t column = ((int64_t) chunkX << 32) | (uint32_t) chunkZ;
    if (getWorldOf(level).getActorLoadedChunks(level.getDimensionType()).count(column) != 0)
        return false;

    if (actor.shouldSave() && level.isStorageOpen()) {
        std::vector<Tag> entities = level.loadEntities(chunkX, chunkZ);
        entities.push_back(actor.saveNbt());
        level.saveEntities(chunkX, chunkZ, entities);
    }

    mDetachedActors.push_back(actor.getUniqueId());
    level.releaseChunkIfUnused(chunkX, chunkZ);
    return true;
}

void ServerNetworkHandler::syncActorAttributes(ServerActor &actor) {
    UpdateAttributesPacket packet;
    packet.mRuntimeActorId = (int64_t) actor.getRuntimeId();
    packet.mTick = 0;
    packet.mAttributes = actor.getAttributes().getAll();

    _sendToViewers(actor, packet);
    actor.getAttributes().takeChanged();
}

void ServerNetworkHandler::syncActorScale(ServerActor &actor, float scale) {
    EntityDataMap metadata;
    EntityDataEntry entry;
    entry.mId = ACTOR_DATA_SCALE;
    entry.mFormat = EntityDataFormat::Float;
    entry.mFloatValue = scale;
    metadata.mEntries.push_back(entry);
    sendActorMetadata(actor, metadata);
}

void ServerNetworkHandler::syncActorFlags(ServerActor &actor) {
    SetActorDataPacket packet;
    packet.mRuntimeActorId = (int64_t) actor.getRuntimeId();
    packet.mTick = 0;

    EntityDataEntry flags;
    flags.mId = ActorFlags::FLAGS_DATA_ID;
    flags.mFormat = EntityDataFormat::Long;
    flags.mLongValue = actor.getFlags().getLowBits();
    packet.mMetadata.mEntries.push_back(flags);

    EntityDataEntry flags2;
    flags2.mId = ActorFlags::FLAGS_2_DATA_ID;
    flags2.mFormat = EntityDataFormat::Long;
    flags2.mLongValue = actor.getFlags().getHighBits();
    packet.mMetadata.mEntries.push_back(flags2);


    EntityDataEntry flags3;

    flags3.mId = ActorFlags::FLAGS_3_DATA_ID;

    flags3.mFormat = EntityDataFormat::Long;

    flags3.mLongValue = actor.getFlags().getExtendedBits();
    packet.mMetadata.mEntries.push_back(flags3);


    EntityDataEntry nameplateDistance;

    nameplateDistance.mId = ActorFlags::NAMEPLATE_RENDER_DISTANCE_DATA_ID;

    nameplateDistance.mFormat = EntityDataFormat::Float;

    nameplateDistance.mFloatValue = actor.getNameplateRenderDistance();

    packet.mMetadata.mEntries.push_back(nameplateDistance);

    EntityDataEntry visibleEffects;
    visibleEffects.mId = ActorFlags::VISIBLE_MOB_EFFECTS_DATA_ID;
    visibleEffects.mFormat = EntityDataFormat::Long;
    visibleEffects.mLongValue = actor.getVisibleEffectsData();
    packet.mMetadata.mEntries.push_back(visibleEffects);

    packet.mProperties = buildActorProperties(actor);

    _sendToViewers(actor, packet);
    actor.markFlagsSynced();
}

void ServerNetworkHandler::_sendActorChanges() {
    SetActorDataPacket packet;
    packet.mTick = (int64_t) mCurrentTick;
    for (auto &entry: mActors) {
        ServerActor &actor = *entry.second;
        // a skipped far viewer keeps the move owed: the next tick tries again
        if (actor.hasKind<MobFlagComponent>() && actor.needsMovementSync() && broadcastActorMove(actor))
            actor.markMovementSynced();
        actor.updateMovingFlag();
        if (actor.getAttributes().takeChanged())
            syncActorAttributes(actor);
        packet.mMetadata.mEntries.clear();
        actor.takeChangedData(packet.mMetadata);
        if (packet.mMetadata.mEntries.empty())
            continue;

        packet.mRuntimeActorId = (int64_t) actor.getRuntimeId();
        _sendToViewers(actor, packet);
    }
}

void ServerNetworkHandler::syncActorFirework(ServerActor &actor) {
    SetActorDataPacket packet;
    packet.mRuntimeActorId = (int64_t) actor.getRuntimeId();
    packet.mTick = 0;

    EntityDataEntry firework;
    firework.mId = FireworksRocketActor::ITEM_DATA_ID;
    firework.mFormat = EntityDataFormat::Nbt;
    firework.mNbtValue = actor.getProjectileData().mFireworkData;
    packet.mMetadata.mEntries.push_back(firework);

    broadcastToSpawned(packet);
}

void ServerNetworkHandler::syncActorProperties(ServerActor &actor) {
    SetActorDataPacket packet;
    packet.mRuntimeActorId = (int64_t) actor.getRuntimeId();
    packet.mProperties = buildActorProperties(actor);
    packet.mTick = (int64_t) mCurrentTick;

    broadcastToSpawned(packet);
}

void ServerNetworkHandler::queueActorCommand(Actor &actor, const std::string &command) {
    QueuedActorCommand queued;
    queued.mExecutor = actor.getRuntimeId();
    queued.mLevel = &getLevelFor(actor);
    queued.mPosition = actor.getPosition();
    queued.mRotation = actor.getRotation();
    queued.mCommand = !command.empty() && command[0] == '/' ? command.substr(1) : command;
    mQueuedActorCommands.push_back(std::move(queued));
}

void ServerNetworkHandler::runQueuedActorCommands() {
    if (mQueuedActorCommands.empty())
        return;

    std::vector<QueuedActorCommand> queued;
    queued.swap(mQueuedActorCommands);

    // pack content: game director level, never the console's
    ServerCommandOrigin base(this, CommandPermission::GameDirectors);
    for (const QueuedActorCommand &entry: queued) {
        // an actor gone since still has its command run, @s then finds nobody
        Actor *executor = MobActor::findActor(*this, entry.mExecutor);
        ExecuteCommandOrigin origin(base, executor, entry.mPosition, entry.mRotation, entry.mLevel);
        mCommands.dispatch(origin, entry.mCommand);
    }
}

void ServerNetworkHandler::sendActorNameTag(ServerActor &actor) {
    const int32_t ENTITY_DATA_NAME = 4;

    EntityDataEntry name;
    name.mId = ENTITY_DATA_NAME;
    name.mFormat = EntityDataFormat::String;
    name.mStringValue = actor.getNameTag();

    EntityDataMap metadata;
    metadata.mEntries.push_back(name);

    sendActorMetadata(actor, metadata);
}

void ServerNetworkHandler::sendActorMetadata(ServerActor &actor, const EntityDataMap &metadata) {
    SetActorDataPacket packet;
    packet.mRuntimeActorId = (int64_t) actor.getRuntimeId();
    packet.mMetadata = metadata;
    packet.mTick = (int64_t) mCurrentTick;

    broadcastToSpawned(packet);
}

void ServerNetworkHandler::sendActorMotion(Actor &actor) {
    SetActorMotionPacket packet;
    packet.mRuntimeActorId = (int64_t) actor.getRuntimeId();
    packet.mMotion = actor.getMotion();
    if (actor.isPlayer()) {
        // Viewers get the push on the clock of this player's inputs, as the moves that follow it. With predicted
        // positions they only get the moves.
        auto &player = static_cast<ServerPlayer &>(actor);
        packet.mTick = std::max<int64_t>(0, player.getMovementInputs().lastProcessedTick());
        if (player.isSpawned())
            mNetworkHandler->send(player.getNetworkIdentifier(), packet, mCodecContext);
        if (mProperties.getPredictedKnockback())
            player.predictKnockback(*this);
        else
            sendToActorViewers(player, packet, false);
        return;
    }

    packet.mTick = (uint64_t) mCurrentTick;
    broadcastToSpawned(packet);
}

void ServerNetworkHandler::knockBack(Actor &actor, float deltaX, float deltaZ, float force, float verticalLimit) {
    actor.knockBack(deltaX, deltaZ, force, verticalLimit);
    sendActorMotion(actor);
}

void ServerNetworkHandler::knockBack(Actor &actor, float deltaX, float deltaZ, const KnockbackPreset &preset) {
    actor.knockBack(deltaX, deltaZ, preset.mHorizontalPower, preset.mVerticalPower, preset.mVerticalVelocityCap,
                    preset.mSlowdownScale);
    sendActorMotion(actor);
}

void ServerNetworkHandler::pushFrom(Actor &actor, const Vector3f &origin, float strength, float lift) {
    const Vector3f position = actor.getPosition();

    Vector3f motion = actor.getMotion();
    motion.x = motion.x * 0.5f - (origin.x - position.x) * strength;
    motion.y = motion.y * 0.5f + lift;
    motion.z = motion.z * 0.5f - (origin.z - position.z) * strength;

    actor.setMotion(motion);
    if (actor.isPlayer())
        static_cast<ServerPlayer &>(actor).scheduleKnockback(motion);
    sendActorMotion(actor);
}

void ServerNetworkHandler::broadcastActorEvent(ServerActor &actor, EntityEventType eventType, int32_t data) {
    ActorEventPacket packet;
    packet.mRuntimeActorId = actor.getRuntimeId();
    packet.mEventId = (uint8_t) eventType;
    packet.mEventData = data;
    packet.mHasFirePosition = false;

    broadcastToSpawned(packet);
}

bool ServerNetworkHandler::damageActor(ServerActor &actor, float amount, Actor *attacker, int32_t lootingLevel) {
    return actor.hurt(*this, amount, attacker, lootingLevel);
}

bool ServerNetworkHandler::damageActor(ServerActor &actor, float amount, const ActorDamageSource &source,
                                       int32_t lootingLevel) {
    return actor.hurt(*this, amount, source, lootingLevel);
}

int32_t ServerNetworkHandler::allowCombustion(Actor &victim, int32_t duration, Actor *source,
                                               std::optional<Vector3i> block) {
    EventSignal<ActorCombustBeforeEvent> &combust = block ? mEventBus.before().mActorCombustByBlock
                                                          : mEventBus.before().mActorCombustByActor;
    if (!combust.hasSubscribers())
        return duration;

    ActorCombustBeforeEvent event(victim, source, block, duration);
    combust.emit(event);
    return event.isCancelled() ? 0 : event.mDuration;
}

void ServerNetworkHandler::hurtActor(Actor &actor, float amount, const std::string &deathMessageKey,
                                      std::optional<Vector3i> block) {
    if (ServerPlayer *player = dynamic_cast<ServerPlayer *>(&actor)) {
        hurt(*player, amount, ActorDamageSource::environment(deathMessageKey, player->getName()).fromBlock(block));
        return;
    }

    if (ServerActor *target = dynamic_cast<ServerActor *>(&actor))
        target->hurt(*this, amount, ActorDamageSource::environment(deathMessageKey, target->getName()).fromBlock(block));
}

bool ServerNetworkHandler::broadcastActorMove(ServerActor &actor, bool teleported, const ServerPlayer *except) {
    teleported = teleported || actor.hasTeleported();
    MoveActorAbsolutePacket move;
    move.mRuntimeActorId = (int64_t) actor.getRuntimeId();
    move.mPosition = actor.getPosition();
    move.mPosition.y += actor.getBaseOffset();
    move.mRotation = actor.getRotation();
    move.mOnGround = actor.isOnGround();
    move.mTeleported = teleported;

    BandwidthOptimization::Values values;
    if (teleported || !BandwidthOptimization::valuesOf(*this, actor, values)) {
        _sendToViewers(actor, move, except);
        if (teleported)
            actor.markMovementSynced();
        return true;
    }

    // the viewers whose next move comes later than their client expects, with the ticks until then
    static std::vector<std::pair<ServerPlayer *, int64_t>> farViewers;
    farViewers.clear();
    const int64_t tick = getCurrentTick();
    const bool onGround = actor.isOnGround();
    const bool stepped = actor.hasAutoStepped();
    const Vector3f position = actor.getPosition();
    std::unordered_map<uint64_t, ServerActor::MoveSent> &sent = actor.getMovesSent();
    bool everyone = true;
    _sendToViewers(actor, move, except, [&](ServerPlayer &player) {
        ServerActor::MoveSent &last = sent[player.getRuntimeId()];
        int64_t gap = 0;
        // a landing, a lift-off or a step climbed goes out at once
        if (last.mOnGround == onGround && !stepped) {
            const Vector3f &viewer = player.getPosition();
            const float dx = position.x - viewer.x;
            const float dy = position.y - viewer.y;
            const float dz = position.z - viewer.z;
            gap = BandwidthOptimization::allowedGap(values, std::sqrt(dx * dx + dy * dy + dz * dz));
        }
        if (tick < last.mTick + gap) {
            everyone = false;
            return false;
        }
        last.mTick = tick;
        last.mOnGround = onGround;
        if (gap <= CLIENT_MOVE_TICKS)
            return true;
        farViewers.emplace_back(&player, gap);
        return false;
    });
    for (const auto &[player, gap]: farViewers) {
        MoveActorDeltaPacket slow;
        slow.mRuntimeActorId = actor.getRuntimeId();
        slow.mHasX = slow.mHasY = slow.mHasZ = true;
        slow.mX = move.mPosition.x;
        slow.mY = move.mPosition.y;
        slow.mZ = move.mPosition.z;
        slow.mHasPitch = slow.mHasYaw = slow.mHasHeadYaw = true;
        slow.mPitch = move.mRotation.x;
        slow.mYaw = move.mRotation.y;
        slow.mHeadYaw = move.mRotation.z;
        slow.mOnGround = onGround;
        slow.mTicks = (uint64_t) gap;
        mNetworkHandler->send(player->getNetworkIdentifier(), slow, mCodecContext);
    }
    return everyone;
}

void ServerNetworkHandler::_sendToViewers(const ServerActor &actor, const Packet &packet, const ServerPlayer *except,
                                          const std::function<bool(ServerPlayer &)> &accept) {
    // sendToMany snapshots the identifiers before any hook or filter can change the viewers
    static std::vector<std::reference_wrapper<const NetworkIdentifier>> viewers;
    viewers.clear();
    if (accept) {
        for (ServerPlayer *player: actor.getViewers()) {
            if (player->isSpawned() && player != except && accept(*player))
                viewers.emplace_back(player->getNetworkIdentifier());
        }
    } else {
        for (ServerPlayer *player: actor.getViewers()) {
            if (player->isSpawned() && player != except)
                viewers.emplace_back(player->getNetworkIdentifier());
        }
    }
    mNetworkHandler->sendToMany(viewers, packet, mCodecContext);
}

void ServerNetworkHandler::playActorAnimation(ServerActor &actor, const std::string &animation) {
    AnimateEntityPacket packet;
    packet.mAnimation = animation;
    packet.mRuntimeActorIds.push_back(actor.getRuntimeId());
    _sendToViewers(actor, packet);
}

void ServerNetworkHandler::broadcastToSpawned(const Packet &packet) {
    if (mNetworkHandler->hasSendHook() || mNetworkHandler->hasOutboundFilter()) {
        for (auto &entry: mPlayers) {
            if (entry.second.isSpawned())
                mNetworkHandler->send(entry.first, packet, mCodecContext);
        }
        return;
    }

    thread_local std::vector<std::reference_wrapper<const NetworkIdentifier>> recipients;
    recipients.clear();
    for (const auto &entry: mPlayers) {
        if (entry.second.isSpawned())
            recipients.emplace_back(entry.first);
    }
    if (!recipients.empty())
        mNetworkHandler->sendToMany(recipients, packet, mCodecContext);
}

void ServerNetworkHandler::spawnParticleEffect(Level &level, const std::string &identifier, const Vector3f &position) {
    spawnParticleEffect(level, identifier, position, nullptr, nullptr);
}

void ServerNetworkHandler::spawnParticleEffect(Level &level, const std::string &identifier, const Vector3f &position,
                                               const std::string *molangJson, ServerPlayer *viewer) {
    SpawnParticleEffectPacket packet;
    packet.mDimensionId = level.getDimensionId();
    packet.mUniqueActorId = -1;
    packet.mPosition = position;
    packet.mIdentifier = identifier;
    packet.mHasMolangVariablesJson = molangJson != nullptr;
    if (molangJson != nullptr)
        packet.mMolangVariablesJson = *molangJson;

    EventSignal<WorldEffectBeforeEvent> &particle = mEventBus.before().mWorldParticle;
    if (particle.hasSubscribers()) {
        std::vector<NetworkIdentifier> viewers;
        for (auto &entry: mPlayers) {
            if (entry.second.isSpawned() && entry.second.isIn(level) && (viewer == nullptr || &entry.second == viewer))
                viewers.push_back(entry.first);
        }
        WorldEffectBeforeEvent event(level, position, packet, viewers);
        particle.emit(event);
        if (!event.isCancelled())
            mNetworkHandler->sendToMany(viewers, packet, mCodecContext);
        return;
    }

    if (viewer != nullptr) {
        if (viewer->isSpawned())
            mNetworkHandler->send(viewer->getNetworkIdentifier(), packet, mCodecContext);
        return;
    }
    for (auto &entry: mPlayers) {
        if (entry.second.isSpawned() && entry.second.isIn(level))
            mNetworkHandler->send(entry.first, packet, mCodecContext);
    }
}

void ServerNetworkHandler::playLevelSound(Level &level, const std::string &sound, const Vector3f &position,
                                          const std::string &actorType, int32_t extraData) {
    LevelSoundEventPacket packet;
    packet.mSound = sound;
    packet.mPosition = position;
    packet.mExtraData = extraData;
    packet.mActorType = actorType;
    packet.mIsBabyMob = false;
    packet.mDisableRelativeVolume = false;
    packet.mActorUniqueId = -1;
    packet.mHasFirePosition = false;

    BlockActionHandler::broadcastToViewers(*this, level, position, packet);
}

void ServerNetworkHandler::playBlockSound(Level &level, const std::string &sound, const Vector3f &position,
                                          int32_t blockHash, const std::string &actorType) {
    LevelSoundEventPacket packet;
    packet.mSound = sound;
    packet.mPosition = position;
    packet.mExtraData = blockHash;
    packet.mExtraDataIsBlock = true;
    packet.mActorType = actorType;
    packet.mIsBabyMob = false;
    packet.mDisableRelativeVolume = false;
    packet.mActorUniqueId = -1;
    packet.mHasFirePosition = false;

    BlockActionHandler::broadcastToViewers(*this, level, position, packet);
}

void ServerNetworkHandler::playNamedSound(Level &level, const std::string &sound, const Vector3f &position,
                                          float volume, float pitch) {
    PlaySoundPacket packet;
    packet.mSound = sound;
    packet.mPosition = position;
    packet.mVolume = volume;
    packet.mPitch = pitch;

    EventSignal<WorldEffectBeforeEvent> &worldSound = mEventBus.before().mWorldSound;
    if (worldSound.hasSubscribers()) {
        std::vector<NetworkIdentifier> viewers;
        for (auto &entry: mPlayers) {
            if (entry.second.isSpawned() && entry.second.isIn(level))
                viewers.push_back(entry.first);
        }
        WorldEffectBeforeEvent event(level, position, packet, viewers);
        worldSound.emit(event);
        if (!event.isCancelled())
            mNetworkHandler->sendToMany(viewers, packet, mCodecContext);
        return;
    }

    for (auto &entry: mPlayers) {
        if (entry.second.isSpawned() && entry.second.isIn(level))
            mNetworkHandler->send(entry.first, packet, mCodecContext);
    }
}

void ServerNetworkHandler::spawnItemActor(Level &level, const std::string &typeId, int32_t amount,
                                          const Vector3f &position) {
    Item item;
    if (!StringToItemParser::getInstance().parse(typeId, item))
        return;

    std::shared_ptr<ItemDefinition> definition = mItemDefinitions.getDefinition(item.getIdentifier());
    if (definition == nullptr)
        return;

    ItemStack stack;
    stack.mDefinition = definition;
    stack.mBlockDefinition = mBlockDefinitions.getDefinition(item.getIdentifier());
    stack.mCount = amount < 1 ? 1 : amount;

    ItemActorHandler::dropItem(*this, level, position, stack, ItemActorHandler::randomDropMotion(),
                               ItemActorHandler::DROP_PICKUP_DELAY);
}

void ServerNetworkHandler::sendActionBar(ServerPlayer &player, const std::string &text, bool json) {
    player.sendActionBar(text, json);
}

void ServerNetworkHandler::sendTitle(ServerPlayer &player, const std::string &text, bool json) {
    player.sendTitleText(text, json);
}

void ServerNetworkHandler::applyActorEffect(ServerActor &actor, int32_t effectId, int32_t amplifier,
                                            int32_t durationTicks, bool particles) {
    MobEffectPacket packet;
    packet.mRuntimeActorId = actor.getRuntimeId();
    packet.mEvent = MobEffectPacket::Event::Add;
    packet.mEffectId = effectId;
    packet.mAmplifier = amplifier;
    packet.mParticles = particles;
    packet.mDuration = durationTicks;
    packet.mTick = (uint64_t) mCurrentTick;
    packet.mAmbient = false;

    broadcastToSpawned(packet);
}

void ServerNetworkHandler::playSoundFor(ServerPlayer &player, const std::string &sound, const Vector3f &position,
                                        float volume, float pitch) {
    PlaySoundPacket packet;
    packet.mSound = sound;
    packet.mPosition = position;
    packet.mVolume = volume;
    packet.mPitch = pitch;
    EventSignal<WorldEffectBeforeEvent> &worldSound = mEventBus.before().mWorldSound;
    if (worldSound.hasSubscribers()) {
        std::vector<NetworkIdentifier> viewers{player.getNetworkIdentifier()};
        WorldEffectBeforeEvent event(getLevelFor(player), position, packet, viewers);
        worldSound.emit(event);
        if (!event.isCancelled())
            mNetworkHandler->sendToMany(viewers, packet, mCodecContext);
        return;
    }
    mNetworkHandler->send(player.getNetworkIdentifier(), packet, mCodecContext);
}


void ServerNetworkHandler::clearPlayerCamera(ServerPlayer &player) {
    CameraInstructionPacket packet;
    packet.mHasClear = true;
    packet.mClear = true;
    mNetworkHandler->send(player.getNetworkIdentifier(), packet, mCodecContext);
}

void ServerNetworkHandler::syncPlayerAttributes(ServerPlayer &player) {
    _sendAttributes(player);
}

void ServerNetworkHandler::sendJsonMessage(ServerPlayer &player, const std::string &json) {
    TextPacket packet;
    packet.mType = TextPacket::Type::Json;
    packet.mMessage = json;
    mNetworkHandler->send(player.getNetworkIdentifier(), packet, mCodecContext);
}

void ServerNetworkHandler::playPlayerAnimation(ServerPlayer &player, const std::string &animation) {
    AnimateEntityPacket packet;
    packet.mAnimation = animation;
    packet.mRuntimeActorIds.push_back(player.getRuntimeId());
    broadcastToSpawned(packet);
}


namespace {
    // in the world database, not under players/: a player of that name would save over the file
    const char *const WORLD_DYNAMIC_PROPERTIES_KEY = "falcon_world_dynamic_properties";
    const char *const LEGACY_WORLD_DYNAMIC_PROPERTIES = "world_dynamic_properties";
}

void ServerNetworkHandler::loadWorldDynamicProperties() {
    mWorldDynamicPropertiesUnreadable = false;
    Level &overworld = mWorlds.getDefault().getOverworld();
    Tag data;
    if (!overworld.loadSavedData(WORLD_DYNAMIC_PROPERTIES_KEY, data, false)) {
        if (overworld.hasSavedData(WORLD_DYNAMIC_PROPERTIES_KEY)) {
            mWorldDynamicPropertiesUnreadable = true;
            LOG_WARN(LogAreaID::Server, "The stored world dynamic properties are unreadable: kept as is, not saved");
            return;
        }
        // a player save in its place holds more than this one key: not ours, left to that player
        Tag legacy;
        if (!mPlayerData.loadData(LEGACY_WORLD_DYNAMIC_PROPERTIES, legacy) || !legacy.isCompound()
            || legacy.getKeys().size() != 1 || !legacy.contains("DynamicProperties"))
            return;
        if (!overworld.saveSavedData(WORLD_DYNAMIC_PROPERTIES_KEY, legacy, false))
            return;
        mPlayerData.removeData(LEGACY_WORLD_DYNAMIC_PROPERTIES);
        data = std::move(legacy);
    }

    const Tag *properties = data.get("DynamicProperties");
    if (properties != nullptr)
        deserializeDynamicProperties(*properties, mWorldDynamicProperties);
}

void ServerNetworkHandler::saveWorldDynamicProperties(bool checked) {
    Level &overworld = mWorlds.getDefault().getOverworld();
    if (!overworld.isStorageOpen() || mWorldDynamicPropertiesUnreadable)
        return;
    Tag data = Tag::ofCompound();
    data.put("DynamicProperties", serializeDynamicProperties(mWorldDynamicProperties));
    if (!overworld.saveSavedData(WORLD_DYNAMIC_PROPERTIES_KEY, data, false) && checked)
        throw std::runtime_error("Could not save world dynamic properties");
}


void ServerNetworkHandler::explodeAfterActors(Level &level, Vector3f center, double size,
                                              const ServerActor &source, bool fromTnt) {
    bool breakBlocks = true;
    double fireChance = 0;
    EventSignal<ActorExplodeBeforeEvent> &explode = mEventBus.before().mActorExplode;
    if (explode.hasSubscribers()) {
        ActorExplodeBeforeEvent event(level, source, center, size);
        explode.emit(event);
        if (event.isCancelled())
            return;
        size = event.mSize;
        breakBlocks = event.mBreakBlocks;
        fireChance = event.mFireChance;
    }

    if (mTickingActors) {
        const PendingExplosion pending{&level, center, size, source.getUniqueId(), fromTnt};
        if (breakBlocks && fireChance == 0)
            mPendingExplosions.push_back(pending);
        else
            mConfiguredExplosions.push_back({pending, breakBlocks, fireChance});
        return;
    }

    Explosion explosion(*this, level, center, size, &source, fromTnt);
    explosion.setFireChance(fireChance);
    if (breakBlocks)
        explosion.explode();
    else
        explosion.explodeWithoutBlocks();
}

namespace {
    const size_t CROWDED_EXPLOSIONS = 16;
    const size_t APART_EXPLOSIONS = 32;
}

void ServerNetworkHandler::_flushExplosions() {
    if (mConfiguredExplosions.empty() && mPendingExplosions.empty())
        return;

    // thousands of blocks broken in a few columns: each player seeing a column is looked up once for all of them
    // drops last, shown once the blocks they come out of are gone
    const ItemActorHandler::DropBatch dropBatch(*this);
    const BlockActionHandler::ViewerBatch viewerBatch(*this, true);
    for (const ConfiguredExplosion &configured: std::exchange(mConfiguredExplosions, {})) {
        const PendingExplosion &pending = configured.mExplosion;
        const auto source = mActors.find(pending.mSourceId);
        Explosion explosion(*this, *pending.mLevel, pending.mCenter, pending.mSize,
                            source == mActors.end() ? nullptr : source->second.get(), pending.mFromTnt);
        explosion.setFireChance(configured.mFireChance);
        if (configured.mBreakBlocks)
            explosion.explode();
        else
            explosion.explodeWithoutBlocks();
    }
    if (mPendingExplosions.empty())
        return;

    // the order within a tick is no one's to rely on: the explosions that break nothing (in water) go first,
    // over blocks that stay as they are, and share one read of them
    const auto quietEnd = std::stable_partition(
            mPendingExplosions.begin(), mPendingExplosions.end(), [this](const PendingExplosion &pending) {
                const auto source = mActors.find(pending.mSourceId);
                return source != mActors.end()
                       && ((!source->second->explodesUnderwater()
                            && Explosion::breaksNothingAt(*pending.mLevel, pending.mCenter))
                           || (pending.mSize >= 0.1
                               && Explosion::isReachEmpty(*pending.mLevel, pending.mCenter, pending.mSize)));
            });
    const size_t quietCount = (size_t) (quietEnd - mPendingExplosions.begin());
    // neighbours one after the other: the read of the blocks around one serves the next
    const auto byPlace = [](const PendingExplosion &left, const PendingExplosion &right) {
        const int32_t leftX = (int32_t) std::floor(left.mCenter.x) >> 5;
        const int32_t rightX = (int32_t) std::floor(right.mCenter.x) >> 5;
        if (leftX != rightX)
            return leftX < rightX;
        const int32_t leftZ = (int32_t) std::floor(left.mCenter.z) >> 5;
        const int32_t rightZ = (int32_t) std::floor(right.mCenter.z) >> 5;
        if (leftZ != rightZ)
            return leftZ < rightZ;
        return ((int32_t) std::floor(left.mCenter.y) >> 4) < ((int32_t) std::floor(right.mCenter.y) >> 4);
    };
    // the others too: many of them go off in the air and leave the blocks as they were
    std::stable_sort(mPendingExplosions.begin(), quietEnd, byPlace);
    std::stable_sort(quietEnd, mPendingExplosions.end(), byPlace);

    // a block falling or an orb dropping out of one explosion joins the targets of the next ones
    mActorChanges.clear();
    mJoinedTracked = true;
    struct JoinedScope {
        bool &mTracked;
        ~JoinedScope() {
            mTracked = false;
        }
    } joinedScope{mJoinedTracked};

    // the sky light of a column an explosion digs into is worked out once, after the last explosion
    struct SkyLightScope {
        std::vector<Level *> mLevels;
        ~SkyLightScope() {
            for (Level *level: mLevels)
                level->endSkyLightBatch();
        }
    } skyLight;
    for (const PendingExplosion &pending: mPendingExplosions) {
        if (std::find(skyLight.mLevels.begin(), skyLight.mLevels.end(), pending.mLevel) == skyLight.mLevels.end()) {
            skyLight.mLevels.push_back(pending.mLevel);
            pending.mLevel->beginSkyLightBatch();
        }
    }

    ExplosionBatch batch(*this);
    batch.setFollowingJoins(true);

    // the ones that break nothing: plugins and scripts have their say on each, then every push is worked out
    // at once on every core, then each explosion ends in turn (damage, items, effects)
    {
        Level *quietLevel = quietCount == 0 ? nullptr : mPendingExplosions[0].mLevel;
        std::vector<std::unique_ptr<Explosion>> quiet;
        std::vector<ExplosionBatch::QuietBlast> blasts;
        std::vector<size_t> ranks;
        for (size_t index = 0; index < quietCount; ++index) {
            const PendingExplosion pending = mPendingExplosions[index];
            const auto source = mActors.find(pending.mSourceId);
            const ServerActor *sourceActor = source == mActors.end() ? nullptr : source->second.get();
            std::unique_ptr<Explosion> explosion(
                    new Explosion(*this, *pending.mLevel, pending.mCenter, pending.mSize, sourceActor, pending.mFromTnt));
            explosion->setBatch(&batch);
            if (!explosion->explodeA())
                continue;

            if (pending.mLevel == quietLevel && sourceActor != nullptr) {
                ranks.push_back(blasts.size());
                blasts.push_back(ExplosionBatch::QuietBlast{pending.mCenter, explosion->getSize(), sourceActor});
            } else {
                ranks.push_back(SIZE_MAX);
            }
            quiet.push_back(std::move(explosion));
        }
        if (quietLevel != nullptr)
            batch.settleQuiet(*quietLevel, blasts);
        for (size_t index = 0; index < quiet.size(); ++index) {
            if (ranks[index] != SIZE_MAX)
                quiet[index]->setSettledAs(ranks[index]);
            quiet[index]->explodeB();
        }
    }

    // the ones left break blocks, one after the other; when they are many their rays and their pushes are
    // shared out to helper threads kept awake until the last one
    batch.setCrowded(mPendingExplosions.size() - quietCount >= CROWDED_EXPLOSIONS);
    std::vector<Vector3f> centers;
    for (const PendingExplosion &pending: mPendingExplosions)
        centers.push_back(pending.mCenter);

    // when nothing can call an explosion off (no plugin, no script listening before it), the ones standing
    // apart are worked out together on every core while this thread ends them one by one
    size_t apartEnd = quietCount;
    if (mPendingExplosions.size() - quietCount >= APART_EXPLOSIONS
        && !mEventBus.before().mExplosion.hasSubscribers()
        && !mScriptEngine.hasSubscribers("before.explosion")) {
        batch.setCrowded(false);
        Level *apartLevel = mPendingExplosions[quietCount].mLevel;
        std::vector<std::unique_ptr<Explosion>> apart;
        std::vector<Explosion *> apartList;
        const size_t pendingEnd = mPendingExplosions.size();
        // the others first in the list, the ones of another level left for the loop below
        std::stable_partition(mPendingExplosions.begin() + (std::ptrdiff_t) quietCount, mPendingExplosions.end(),
                              [apartLevel](const PendingExplosion &pending) { return pending.mLevel == apartLevel; });
        for (size_t index = quietCount; index < pendingEnd && mPendingExplosions[index].mLevel == apartLevel; ++index) {
            const PendingExplosion pending = mPendingExplosions[index];
            const auto source = mActors.find(pending.mSourceId);
            apart.emplace_back(new Explosion(*this, *pending.mLevel, pending.mCenter, pending.mSize,
                                             source == mActors.end() ? nullptr : source->second.get(), pending.mFromTnt));
            apart.back()->setBatch(&batch);
            apartList.push_back(apart.back().get());
            apartEnd = index + 1;
        }
        batch.runApart(*apartLevel, apartList);
    }

    // by index: an explosion may queue another
    for (size_t index = apartEnd; index < mPendingExplosions.size(); ++index) {
        const PendingExplosion pending = mPendingExplosions[index];
        if (index < centers.size())
            batch.setUpcoming(centers.data() + index, centers.size() - index);
        else
            batch.setUpcoming(nullptr, 0);
        const auto source = mActors.find(pending.mSourceId);
        Explosion explosion(*this, *pending.mLevel, pending.mCenter, pending.mSize,
                            source == mActors.end() ? nullptr : source->second.get(), pending.mFromTnt);
        explosion.setBatch(&batch);
        explosion.explode();
    }
    mPendingExplosions.clear();
}

bool ServerNetworkHandler::_queuePostMoveMobPush(ServerActor &actor) {
    if (&actor != mMovingActor)
        return false;

    const entt::const_handle entity = std::as_const(actor).getLevelEntity();
    if (!entity || !entity.all_of<MobFlagComponent>()
        || !static_cast<const MobActor &>(actor).getPushPresets().mPresets.empty())
        return false;

    mPostMoveMobPushes.push_back({actor.getUniqueId(), entity.registry(), entity.entity(), actor.getDimension()});
    return true;
}

MobActor *ServerNetworkHandler::_resolvePostMoveMob(const ActorTickMembership &queued) {
    auto *actor = getActor(queued.mUniqueId);
    if (actor == nullptr)
        return nullptr;

    const auto entity = actor->getLevelEntity();
    if (entity.registry() != queued.mRegistry || entity.entity() != queued.mEntity
        || actor->getDimension() != queued.mDimension || !entity.all_of<MobFlagComponent>())
        return nullptr;

    return static_cast<MobActor *>(actor);
}

void ServerNetworkHandler::_applyPostMoveMobPushes() {
    if (mPostMoveMobPushes.empty())
        return;

    ProfilerScopedSection physics(mProfiler, ProfilerSection::ActorPhysics, true);
    _syncActorIndexPositions();
    for (const ActorTickMembership &queued: mPostMoveMobPushes) {
        auto *mob = _resolvePostMoveMob(queued);
        if (mob != nullptr && mob->isAlive() && !mob->isExpired())
            ActorPushSystem::applyAfterMove(*this, *mob);
    }
    mPostMoveMobPushes.clear();
}

void ServerNetworkHandler::_applyPostMovePlayerPushes() {
    if (mPostMovePlayerPushes.empty())
        return;

    ProfilerScopedSection physics(mProfiler, ProfilerSection::ActorPhysics, true);
    _syncActorIndexPositions();
    const auto getPendingPlayer = [this](const PlayerPushMembership &queued) -> ServerPlayer * {
        auto *player = _getPlayer(queued.mNetworkId);
        if (player == nullptr || player->getUniqueId() != queued.mActor.mUniqueId)
            return nullptr;
        const auto entity = player->getLevelEntity();
        return entity.registry() == queued.mActor.mRegistry && entity.entity() == queued.mActor.mEntity && entity
                               && player->getDimension() == queued.mActor.mDimension
                       ? player : nullptr;
    };
    for (const auto &queued: mPostMovePlayerPushes) {
        auto *player = getPendingPlayer(queued);
        if (player != nullptr && ActorPushSystem::hasPlayerPushRequest(*this, *player))
            ActorPushSystem::applyAfterPlayerMove(*this, *player);
        if (auto *remaining = getPendingPlayer(queued))
            remaining->getLevelEntity().remove<PushActorsRequestComponent>();
    }
    mPostMovePlayerPushes.clear();
}

bool ServerNetworkHandler::_queuePostMoveMobAi(MobActor &mob) {
    if (&mob != mMovingActor)
        return false;

    const auto entity = mob.getLevelEntity();
    if (!entity)
        return false;

    auto *registry = entity.registry();
    const auto level = std::find_if(mPostMoveMobAiLevels.begin(), mPostMoveMobAiLevels.end(),
                                    [registry](const MobAiLevel &candidate) {
        return candidate.mRegistry == registry && !candidate.mLifetime.expired();
    });
    const size_t index = static_cast<size_t>(level - mPostMoveMobAiLevels.begin());
    if (level == mPostMoveMobAiLevels.end())
        mPostMoveMobAiLevels.push_back({registry, registry->ctx().get<std::shared_ptr<ActorRegistryLifetime>>()});
    entity.emplace_or_replace<PostMoveMobAiRequestComponent>(mPostMoveMobAiRun);
    mPostMoveMobAi.push_back({mob.getUniqueId(), entity.entity(), index});
    return true;
}

void ServerNetworkHandler::_applyPostMoveMobAi(std::vector<int64_t> &expired) {
    if (mPostMoveMobAi.empty())
        return;

    _syncActorIndexPositions();
    using Request = const PostMoveMobAiRequestComponent;
    using Controls = const MoveControlComponent;
    using RequestView = decltype(std::declval<const entt::registry &>().view<Request, const ActorOwnerComponent,
                                                                         const MobFlagComponent, Controls>());
    std::vector<RequestView> views;
    views.reserve(mPostMoveMobAiLevels.size());
    for (const auto &level: mPostMoveMobAiLevels) {
        if (level.mLifetime.expired())
            views.emplace_back();
        else
            views.push_back(std::as_const(*level.mRegistry).view<Request, const ActorOwnerComponent,
                                                               const MobFlagComponent, Controls>());
    }

    const auto resolve = [&](const MobAiEntry &queued) -> MobActor * {
        const auto &view = views[queued.mLevel];
        if (mPostMoveMobAiLevels[queued.mLevel].mLifetime.expired() || !view.contains(queued.mEntity)
            || view.get<Request>(queued.mEntity).mRun != mPostMoveMobAiRun)
            return nullptr;

        auto *mob = static_cast<MobActor *>(view.get<const ActorOwnerComponent>(queued.mEntity).mActor);
        // a caller holding the mutable owner map can extract an actor without destroying its registry entry
        if (mActorMapExposed && getActor(queued.mUniqueId) != mob)
            return nullptr;
        return mob;
    };
    const auto ready = [&](const MobAiEntry &queued) -> MobActor * {
        auto *mob = resolve(queued);
        return mob != nullptr && mob->isAlive() && !mob->isExpired() ? mob : nullptr;
    };
    const auto runPhase = [&](const auto &tick) {
        // a callback can remove or transfer a mob before its next system runs
        for (const MobAiEntry &queued: mPostMoveMobAi) {
            if (auto *mob = ready(queued))
                tick(queued, *mob);
        }
    };
    runPhase([&](const MobAiEntry &queued, MobActor &mob) {
        const auto &registry = std::as_const(*mPostMoveMobAiLevels[queued.mLevel].mRegistry);
        if (const auto *component = registry.try_get<GoalSelectorComponent>(queued.mEntity)) {
            // A goal can transfer its actor or destroy the level that owned the selector.
            const auto selector = component->mSelector;
            GoalSelectorSystem::tick(*this, mob, *selector);
        }
        if (auto *current = ready(queued))
            current->_syncTarget(*this);
        if (auto *current = ready(queued))
            current->_tickInstantDespawn(*this);
    });
    const auto runControlPhase = [&](const auto &tick) {
        runPhase([&](const MobAiEntry &, MobActor &mob) { tick(mob); });
    };
    // round robin: always from the first mob of the map, the ones that ask for a path every tick would take every
    // search and the rest of a crowd would stand still
    size_t firstSearcher = 0;
    if (mNextPathSearcher != 0) {
        const auto next = std::find_if(mPostMoveMobAi.begin(), mPostMoveMobAi.end(), [this](const MobAiEntry &queued) {
            return queued.mUniqueId == mNextPathSearcher;
        });
        if (next != mPostMoveMobAi.end())
            firstSearcher = (size_t) (next - mPostMoveMobAi.begin());
        mNextPathSearcher = 0;
    }
    const size_t mobCount = mPostMoveMobAi.size();
    for (size_t turn = 0; turn < mobCount; ++turn) {
        const MobAiEntry &queued = mPostMoveMobAi[(firstSearcher + turn) % mobCount];
        auto *mob = ready(queued);
        if (mob != nullptr && !mob->getNavigation()._tick(*this, *mob, mob->getMoveControl())
            && mNextPathSearcher == 0)
            mNextPathSearcher = queued.mUniqueId;
    }
    // a mob hook inside the move (its gravity check) can send it to another world, which moves its controls: the
    // move runs on copies, written back to the controls the mob has after it
    runControlPhase([this](MobActor &mob) {
        MoveControl move = mob.getMoveControl();
        JumpControl jump = mob.getJumpControl();
        move.tick(*this, mob, jump);
        mob.getMoveControl() = move;
        mob.getJumpControl() = jump;
    });
    runControlPhase([this](MobActor &mob) { mob.getJumpControl().tick(*this, mob); });
    runControlPhase([](MobActor &mob) { mob.getLookControl().tick(mob); });
    runControlPhase([](MobActor &mob) { mob._tickBodyControl(); });
    for (const MobAiEntry &queued: mPostMoveMobAi) {
        const auto *mob = resolve(queued);
        if (mob != nullptr && mob->isExpired()
            && std::find(expired.begin(), expired.end(), queued.mUniqueId) == expired.end())
            expired.push_back(queued.mUniqueId);
    }
    for (const auto &level: mPostMoveMobAiLevels) {
        if (!level.mLifetime.expired())
            level.mRegistry->clear<PostMoveMobAiRequestComponent, PushedByComponent>();
    }
    mPostMoveMobAiLevels.clear();
    mPostMoveMobAi.clear();
}

void ServerNetworkHandler::tickActors() {
    _syncActorIndexPositions();
    mTickingActors = true;
    mPostMoveMobPushes.clear();
    mPostMoveMobAiLevels.clear();
    mPostMoveMobAi.clear();
    ++mPostMoveMobAiRun;
    // the moves of a crowd leave together at the end of the pass
    mNetworkHandler->cork();
    static std::vector<int64_t> expired;
    expired.clear();

    static std::vector<int64_t> tickOrder;
    tickOrder.clear();
    tickOrder.reserve(mActors.size());
    for (auto &entry: mActors)
        tickOrder.push_back(entry.first);

    static TntTickLimit tntLimit;
    const size_t maxTnt = mProperties.getMaxTntPerTick();
    const int maxTntTickTime = mProperties.getMaxTntTickTime();
    tntLimit.begin(*this, mActors, maxTnt == 0 ? TntTickLimit::ANY : maxTnt,
                   maxTntTickTime == 0 ? TntTickLimit::ANY
                                       : mTntBlastTime.getAllowed(maxTntTickTime, getLastTickMilliseconds()));

    for (const int64_t actorId: tickOrder) {
        auto actorEntry = mActors.find(actorId);
        if (actorEntry == mActors.end())
            continue;

        ServerActor &actor = *actorEntry->second;
        if (mProperties.getDifficulty() == Difficulty::Peaceful
            && actor.hasKind<MobFlagComponent>()
            && static_cast<const MobActor &>(actor).shouldRemoveInPeaceful()) {
            expired.push_back(actorId);
            continue;
        }

        Level &level = getLevelFor(actor);
        actor.addLifetimeTick();
        if (actor.tickLimitedLife()) {
            expired.push_back(actorId);
            continue;
        }
        actor.tickCombat(1);

        if (actor.isDead()) {
            actor.addDeathTick();
            actor.tickDeath(*this);
            // the body the fatal hit pushed flies and falls
            if (actor.isKnockedBackOnDeath() && !actor.isExpired())
                actor.tickMovement(*this);
            if (actor.getDeathTicks() >= actor.getDeathDuration() || actor.isExpired())
                expired.push_back(actorId);
            continue;
        }

        // a plugin moves, burns and hurts the actor it draws: blocks, freezing and effects stay out of it
        if (actor.isDrawnByPlugin()) {
            actor.tick(*this);
            continue;
        }

        // before the blocks around it: flowing water would push a held one a bit more every tick
        if (tntLimit.holds(level, actor))
            continue;

        if (actor.hasKind<ExperienceOrbFlagComponent>()
            || actor.hasKind<PaintingFlagComponent>()) {
            actor.tick(*this);
            if (actor.isExpired())
                expired.push_back(actorId);
            continue;
        }

        if (!actor.isProjectile()) {
            // nothing hurts an invulnerable actor: where it breathes is not even looked at; an actor without
            // collision is meant to be inside blocks
            if (actor.hasKind<MobFlagComponent>() && !actor.isInvulnerable() && actor.getPhysics().mHasCollision
                && _suffocates(actor, breathingPointOf(static_cast<const MobActor &>(actor)))
                && !RideSystem::carriesPlayer(*this, actor))
                actor.hurt(*this, ACTOR_SUFFOCATION_DAMAGE,
                           ActorDamageSource::environment("death.attack.inWall", actor.getName()));

            BlockContactSystem::tick(*this, actor);
            if (!actor.isAlive() || &getLevelFor(actor) != &level)
                continue;

            FreezingSystem::tick(*this, actor);
            if (!actor.isAlive())
                continue;
            actor.getEffects().tick(1, this);
            if (actor.refreshVisibleEffects())
                syncActorFlags(actor);
        }

        ProfilerScopedSection projectileSection(mProfiler, ProfilerSection::ActorProjectiles, actor.isProjectile());

        if (actor.isProjectile() && !actor.isExpired())
            ServerAnimations::tick(*this, actor);

        if (actor.hasKind<FireworksRocketFlagComponent>()) {
            auto &rocket = static_cast<FireworksRocketActor &>(actor);
            ProjectileData &firework = actor.getProjectileData();

            ServerPlayer *rider = nullptr;
            if (firework.mFireworkAttached) {
                for (auto &playerEntry: mPlayers) {
                    if (playerEntry.second.getUniqueId() == actor.getOwnerUniqueId()
                        && playerEntry.second.isSpawned())
                        rider = &playerEntry.second;
                }
            }

            const bool crossbowShot = rocket.moveCrossbowShot(level);
            if (rider != nullptr) {
                actor.setPosition(rider->getPosition());
            } else if (!crossbowShot) {
                Vector3f motion = actor.getMotion();
                motion.x *= FIREWORK_HORIZONTAL_ACCELERATION;
                motion.z *= FIREWORK_HORIZONTAL_ACCELERATION;
                motion.y += FIREWORK_VERTICAL_ACCELERATION;

                Vector3f position = actor.getPosition();
                position.x += motion.x;
                position.y += motion.y;
                position.z += motion.z;

                actor.setMotion(motion);
                actor.setPosition(position);
            }

            broadcastActorMove(actor);
            actor.addLifetimeTick();
            ++firework.mFireworkAge;

            const int32_t burstAge = firework.mFireworkLifetime + (crossbowShot ? 1 : 0);
            if (firework.mFireworkAge >= burstAge) {
                broadcastActorEvent(actor, EntityEventType::FireworkParticles);
                playLevelSound(level, LevelSoundEvent::LARGE_BLAST, actor.getPosition());

                if (rider != nullptr && rider->getFlags().get(ActorFlag::Gliding))
                    rider->getFlags().set(ActorFlag::Gliding, true);

                expired.push_back(actorId);
                if (crossbowShot)
                    rocket.damageFromCrossbowBlast(*this, level);
            }

            continue;
        }

        if (actor.isProjectile()) {
            if (_tickProjectile(actor, level))
                expired.push_back(actorId);
            continue;
        }

        mMovingActor = &actor;
        actor.tick(*this);
        mMovingActor = nullptr;
        if (actor.isAlive() && !actor.isExpired())
            ServerAnimations::tick(*this, actor);

        if (actor.isExpired())
            expired.push_back(actorId);
    }

    _applyPostMoveMobPushes();
    _applyPostMovePlayerPushes();
    _applyPostMoveMobAi(expired);

    std::vector<int64_t> expiredClouds;
    // ids first: an effect can kill, and the death's script events can spawn another cloud
    std::vector<int64_t> cloudIds;
    cloudIds.reserve(mLingeringClouds.size());
    for (const auto &entry: mLingeringClouds)
        cloudIds.push_back(entry.first);
    for (const int64_t cloudId: cloudIds) {
        const auto found = mLingeringClouds.find(cloudId);
        if (found == mLingeringClouds.end())
            continue;
        LingeringCloud &cloud = found->second;
        cloud.mAge += 1;

        if (mActors.find(cloudId) == mActors.end() || cloud.mAge > cloud.mWaitTime + cloud.mDuration) {
            expiredClouds.push_back(cloudId);
            continue;
        }

        if (cloud.mAge < cloud.mWaitTime)
            continue;

        cloud.mRadius += cloud.mRadiusPerTick;
        cloud.mNextApply -= 1;

        if (cloud.mNextApply <= 0) {
            cloud.mNextApply = LINGERING_CLOUD_APPLY_INTERVAL;

            const float radiusSquared = cloud.mRadius * cloud.mRadius;
            // one the cloud reached is left alone for a while
            const auto isSpared = [&cloud](const Actor &actor) {
                const auto next = cloud.mNextVictims.find(actor.getUniqueId());
                return next != cloud.mNextVictims.end() && cloud.mAge < next->second;
            };
            std::vector<uint64_t> insidePlayers;

            for (auto &playerEntry: mPlayers) {
                ServerPlayer &nearby = playerEntry.second;
                if (!nearby.isSpawned() || nearby.getDimension() != cloud.mDimension
                    || nearby.getWorldId() != cloud.mWorldId
                    || nearby.getUniqueId() == cloud.mOwnerUniqueId || isSpared(nearby))
                    continue;

                const Vector3f position = nearby.getPosition();
                const float dx = position.x - cloud.mPosition.x;
                const float dy = position.y - cloud.mPosition.y;
                const float dz = position.z - cloud.mPosition.z;
                if (dx * dx + dz * dz > radiusSquared || std::fabs(dy) > 1.0f)
                    continue;

                insidePlayers.push_back(nearby.getRuntimeId());
            }

            std::vector<int64_t> inside;
            for (auto &actorEntry: mActors) {
                ServerActor &nearby = *actorEntry.second;
                if (actorEntry.first == cloudId || !nearby.isAlive() || nearby.isProjectile() || nearby.isDead()
                    || nearby.getDimension() != cloud.mDimension || nearby.getWorldId() != cloud.mWorldId
                    || nearby.getUniqueId() == cloud.mOwnerUniqueId || isSpared(nearby))
                    continue;

                const Vector3f position = nearby.getPosition();
                const float dx = position.x - cloud.mPosition.x;
                const float dy = position.y - cloud.mPosition.y;
                const float dz = position.z - cloud.mPosition.z;
                if (dx * dx + dz * dz > radiusSquared || std::fabs(dy) > 1.0f)
                    continue;

                inside.push_back(actorEntry.first);
            }
            if (!insidePlayers.empty() || !inside.empty()) {
                EventSignal<AreaEffectCloudApplyBeforeEvent> &apply = mEventBus.before().mAreaEffectCloudApply;
                if (apply.hasSubscribers()) {
                    ServerActor *cloudActor = getActor(cloudId);
                    if (cloudActor == nullptr)
                        continue;
                    std::vector<MobEffectInstance> effects;
                    if (cloud.mEffects) {
                        effects = *cloud.mEffects;
                    } else {
                        for (const auto &effect: getPotionEffects(cloud.mPotionId))
                            effects.push_back(potionEffectInstance(effect, LINGERING_CLOUD_DURATION_SHARE));
                    }

                    AreaEffectCloudApplyBeforeEvent event(
                            *cloudActor, getLevelFor(*cloudActor), insidePlayers, inside, std::move(effects),
                            cloud.mAge, cloud.mWaitTime + cloud.mDuration, cloud.mRadius, cloud.mRadiusOnUse,
                            cloud.mRadiusPerTick, cloud.mReapplicationDelay);
                    apply.emit(event);
                    if (getActor(cloudId) == nullptr)
                        continue;
                    if (event.isCancelled()) {
                        insidePlayers.clear();
                        inside.clear();
                    } else if (event.mEffectsChanged) {
                        cloud.mEffects = std::move(event.mEffects);
                    }
                }
            }
            // water and the base brewing potions all wet entities from their clouds
            constexpr int32_t WATER_POTION = 0;
            constexpr int32_t AWKWARD_POTION = 4;
            const bool wetsEntities = !cloud.mEffects && cloud.mPotionId >= WATER_POTION
                                      && cloud.mPotionId <= AWKWARD_POTION;
            // each one it reaches takes from it, until nothing is left
            const auto wear = [&cloud](int64_t uniqueId) {
                cloud.mNextVictims[uniqueId] = cloud.mAge + cloud.mReapplicationDelay;
                cloud.mRadius += cloud.mRadiusOnUse;
            };
            for (const uint64_t id: insidePlayers) {
                if (cloud.mRadius < LINGERING_CLOUD_MIN_RADIUS)
                    break;
                if (ServerPlayer *nearby = getPlayerByRuntimeId(id)) {
                    wear(nearby->getUniqueId());
                    if (wetsEntities) {
                        if (nearby->isOnFire()) {
                            nearby->extinguish();
                            _sendEntityData(*nearby);
                        }
                    } else if (cloud.mEffects)
                        _applyCloudEffects(*nearby, *cloud.mEffects);
                    else
                        applyPotionEffects(*nearby, cloud.mPotionId, LINGERING_CLOUD_DURATION_SHARE,
                                           LINGERING_CLOUD_INSTANT_SHARE);
                }
            }

            // applied after the walk: an instant damage can kill and remove the actor
            for (const int64_t uniqueId: inside) {
                if (cloud.mRadius < LINGERING_CLOUD_MIN_RADIUS)
                    break;
                if (ServerActor *nearby = getActor(uniqueId)) {
                    wear(uniqueId);
                    if (wetsEntities) {
                        if (nearby->isOnFire()) {
                            nearby->extinguish();
                            syncActorFlags(*nearby);
                        }
                        if (auto *mob = dynamic_cast<MobActor *>(nearby))
                            mob->onWaterSplashed(*this);
                    } else if (cloud.mEffects)
                        _applyCloudEffects(*nearby, *cloud.mEffects);
                    else
                        applyPotionEffects(*nearby, cloud.mPotionId, LINGERING_CLOUD_DURATION_SHARE,
                                           LINGERING_CLOUD_INSTANT_SHARE);
                }
            }
        }

        if (cloud.mRadius < LINGERING_CLOUD_MIN_RADIUS) {
            expiredClouds.push_back(cloudId);
            continue;
        }

        if (cloud.mAge % 10 == 0) {
            ServerActor *cloudActor = getActor(cloudId);
            if (cloudActor != nullptr) {
                EntityDataMap metadata;

                EntityDataEntry radius;
                radius.mId = ACTOR_DATA_AREA_EFFECT_CLOUD_RADIUS;
                radius.mFormat = EntityDataFormat::Float;
                radius.mFloatValue = cloud.mRadius;
                metadata.mEntries.push_back(radius);

                EntityDataEntry width;
                width.mId = ACTOR_DATA_WIDTH;
                width.mFormat = EntityDataFormat::Float;
                width.mFloatValue = cloud.mRadius;
                metadata.mEntries.push_back(width);

                sendActorMetadata(*cloudActor, metadata);
            }
        }
    }

    mTickingActors = false;
    // the block updates and drops of the explosions leave with the moves, in one go
    const size_t blasts = mPendingExplosions.size() + mConfiguredExplosions.size();
    const std::chrono::steady_clock::time_point blastsStarted = std::chrono::steady_clock::now();
    _flushExplosions();
    mTntBlastTime.record(blasts, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now()
                                                                           - blastsStarted).count());
    _sendActorChanges();
    mNetworkHandler->uncork();

    for (const int64_t uniqueId: expiredClouds) {
        mLingeringClouds.erase(uniqueId);
        removeActor(uniqueId);
    }

    for (const int64_t uniqueId: expired)
        removeActor(uniqueId);

    for (const int64_t uniqueId: mDetachedActors)
        _unregisterActor(uniqueId);
    mDetachedActors.clear();
}
