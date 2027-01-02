#include "Network/ServerNetworkHandler.h"
#include "Network/ServerNetworkHandlerState.h"

#include "Core/Math/AxisAlignedBB.h"
#include "Core/Math/MathConstants.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Protocol/Packets/ActorEventPacket.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "Protocol/Packets/TakeItemActorPacket.h"
#include "World/Actor/ActorDamageSource.h"
#include "World/Actor/Misc/PaintingActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/Projectile/ProjectileActor.h"
#include "World/Actor/Projectile/ProjectileHitSystem.h"
#include "World/Actor/Projectile/ProjectileOnHit.h"
#include "World/Actor/Projectile/ProjectileReflection.h"
#include "World/Actor/Projectile/ProjectileSystem.h"
#include "World/Level/Block/Block.h"
#include "World/Level/Block/BlockClip.h"
#include "World/Level/Block/BlockShape.h"
#include "World/Level/Block/LiquidView.h"
#include "World/Level/Block/Systems/DetectorSystem.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Level.h"
#include "World/Level/Vibration/GameEvent.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

namespace {
    const float TRIDENT_RETURN_LIFT = 0.015f;
    const float TRIDENT_RETURN_PULL = 0.05f;
    const float TRIDENT_RETURN_DRAG = 0.95f;
    const float TRIDENT_RETURN_TURN = 20.0f;
    const int32_t TRIDENT_GROUND_TICKS = 5;
    // how long a hit on a player waits for the punch that may send the projectile back
    const int32_t REFLECTION_TICKS = 5;
    // no projectile of the game flies so long
    const int32_t MAX_LIFETIME = 1200;
    const int32_t STUCK_LIFETIME = 1200;
    // below the lowest block by this much an actor is out of the world
    const float VOID_DEPTH = 64.0f;
    // the player box grown by (1, 0.5, 1) picks up a planted projectile
    const float PICKUP_REACH_XZ = 1.0f;
    const float PICKUP_REACH_Y = 0.5f;
    const float WORLD_LIMIT = 30'000'000.0f;
    const float OWNER_REACH = 1.0f;
    // ActorEvent shake, the ticks as its data: the arrow quivers where it lands
    const uint8_t ACTOR_EVENT_SHAKE = 39;
    // blocks per axis a sweep reads through the actor index; wider reads every actor once
    const float SWEEP_INDEX_SPAN = 64.0f;
    const float WIDEST_PLAYER = 2.0f;

    // an actor on the way of a projectile
    struct Met {
        float mAt = 0.0f;
        int64_t mUniqueId = 0;
    };

    bool allowProjectileHit(ServerNetworkHandler &owner, ServerActor &projectile, Level &level,
                            const Vector3f &position, Actor *target, const Vector3i *block) {
        EventSignal<ProjectileHitBeforeEvent> &hit = owner.getEventBus().before().mProjectileHit;
        if (!hit.hasSubscribers())
            return true;

        ProjectileHitBeforeEvent event(projectile, level, position, target,
                                       block != nullptr ? std::optional<Vector3i>(*block) : std::nullopt);
        hit.emit(event);
        return !event.isCancelled();
    }

    AxisAlignedBB boxOf(const Vector3f &feet, float width, float height) {
        const float half = width * 0.5f;
        return AxisAlignedBB(feet.x - half, feet.y, feet.z - half, feet.x + half, feet.y + height, feet.z + half);
    }

    AxisAlignedBB boxOf(const Actor &actor) {
        if (const auto *player = dynamic_cast<const ServerPlayer *>(&actor))
            return boxOf(player->getPosition(), player->getBodyWidth(), player->getBodyHeight());
        if (actor.hasKind<PaintingFlagComponent>())
            return static_cast<const PaintingActor &>(actor).getPaintingBounds();
        const auto &server = static_cast<const ServerActor &>(actor);
        const ActorSize size = server.getSize();
        const Vector3f stretch = server.getBoxStretch();
        return boxOf(actor.getPosition(), size.mWidth, size.mHeight).addCoord(stretch.x, stretch.y, stretch.z);
    }

    bool overlap(const AxisAlignedBB &a, const AxisAlignedBB &b) {
        return a.mMinX < b.mMaxX && a.mMaxX > b.mMinX && a.mMinY < b.mMaxY && a.mMaxY > b.mMinY && a.mMinZ < b.mMaxZ
               && a.mMaxZ > b.mMinZ;
    }

    // where the segment enters the box, as a fraction of it, 0 when it starts inside; -1 when it misses
    float entryOf(const AxisAlignedBB &box, const Vector3f &from, const Vector3f &way) {
        const float origin[3] = {from.x, from.y, from.z};
        const float delta[3] = {way.x, way.y, way.z};
        const float low[3] = {box.mMinX, box.mMinY, box.mMinZ};
        const float high[3] = {box.mMaxX, box.mMaxY, box.mMaxZ};
        float enter = 0.0f;
        float leave = 1.0f;
        for (int axis = 0; axis < 3; ++axis) {
            if (delta[axis] == 0.0f) {
                if (origin[axis] < low[axis] || origin[axis] > high[axis])
                    return -1.0f;
                continue;
            }
            float slabIn = (low[axis] - origin[axis]) / delta[axis];
            float slabOut = (high[axis] - origin[axis]) / delta[axis];
            if (slabIn > slabOut)
                std::swap(slabIn, slabOut);
            enter = std::max(enter, slabIn);
            leave = std::min(leave, slabOut);
            if (enter > leave)
                return -1.0f;
        }
        return enter;
    }

    // items, experience and most projectiles are flown through; a fireball or a wind charge is met
    bool canBeMet(const ServerActor &actor) {
        if (actor.isProjectile()) {
            const auto *projectile = dynamic_cast<const ProjectileActor *>(&actor);
            return projectile != nullptr && projectile->isPickable();
        }
        return !actor.hasKind<ItemActorFlagComponent>() && !actor.hasKind<ExperienceOrbFlagComponent>();
    }

    // whatever carries the actor at the bottom, the actor itself on foot
    const Actor &rootOf(ServerNetworkHandler &owner, const Actor &actor) {
        const Actor *root = &actor;
        for (int depth = 0; depth < 8 && root->isRiding(); ++depth) {
            const Actor *vehicle = owner.getEntity(root->getVehicleId());
            if (vehicle == nullptr)
                break;
            root = vehicle;
        }
        return *root;
    }

    // it has left whoever shot it, with the vehicle and the other passengers, once its next move keeps a block off
    bool hasLeftOwner(ServerNetworkHandler &owner, const ServerActor &projectile) {
        const Actor *shooter = owner.getEntity(projectile.getOwnerUniqueId());
        if (shooter == nullptr || !shooter->sharesLevelWith(projectile))
            return true;

        const Vector3f &motion = projectile.getMotion();
        const AxisAlignedBB way = boxOf(projectile).addCoord(motion.x, motion.y, motion.z)
                                          .expand(OWNER_REACH, OWNER_REACH, OWNER_REACH);
        const Actor &root = rootOf(owner, *shooter);
        if (overlap(way, boxOf(root)) || overlap(way, boxOf(*shooter)))
            return false;
        for (const int64_t passengerId: root.getPassengers()) {
            const Actor *passenger = owner.getEntity(passengerId);
            if (passenger != nullptr && overlap(way, boxOf(*passenger)))
                return false;
        }
        return true;
    }
}

ActorDamageSource ServerNetworkHandler::projectileHitSource(ServerActor &projectile, const Actor &victim,
                                                           const std::string &deathMessageKey,
                                                           const Vector3f &hitPosition) {
    const ProjectileComponent &settings = projectile.getProjectileComponent();
    Actor *shooter = getEntity(projectile.getOwnerUniqueId());
    const Vector3f motion = projectile.getMotion();
    const Vector3f origin(hitPosition.x - motion.x, hitPosition.y - motion.y, hitPosition.z - motion.z);

    ActorDamageSource source = ActorDamageSource::environment(
            settings.mDeathMessageOverride.empty() ? deathMessageKey : settings.mDeathMessageOverride,
            victim.getName());
    source.mDeathMessageParameters.push_back(shooter != nullptr ? shooter->getName() : projectile.getName());
    source.mAttacker = shooter;
    source.fromOrigin(origin).asProjectile().withDamager(&projectile).scalingWithDifficulty(
            settings.mScalesWithDifficulty);
    const std::string identifier = projectile.getIdentifier();
    source.mPushesFromAttacker = identifier == "minecraft:arrow"
                                 || (!projectile.getProjectileData().mShotByScript
                                     && (identifier == "minecraft:snowball" || identifier == "minecraft:egg"
                                         || identifier == "minecraft:thrown_trident"));
    return source;
}

void ServerNetworkHandler::dropProjectileItem(ServerActor &projectile, const Vector3f &position) {
    const ProjectileData &data = projectile.getProjectileData();
    if (data.mPickupItem.isAir())
        return;

    ItemActorHandler::dropItem(*this, getLevelFor(projectile), position, data.mPickupItem,
                               ItemActorHandler::randomDropMotion(), ItemActorHandler::DROP_PICKUP_DELAY);
}

void ServerNetworkHandler::returnProjectileToOwner(ServerPlayer &player, ServerActor &projectile) {
    const ProjectileData &data = projectile.getProjectileData();
    if (data.mPickupItem.isAir())
        return;

    PlayerInventory &inventory = player.getInventory();
    const int slot = data.mFavoredSlot;
    if (slot >= 0 && slot < PlayerInventory::CONTAINER_SIZE && inventory.getItem(slot).isAir()) {
        inventory.setItem(slot, data.mPickupItem);
        player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, slot);
        return;
    }

    std::vector<int> touched;
    if (!inventory.addItem(data.mPickupItem, touched)) {
        dropProjectileItem(projectile, player.getPosition());
        return;
    }

    for (int touchedSlot: touched)
        player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, touchedSlot);
}

void ServerNetworkHandler::plantProjectile(ServerActor &projectile, const Vector3i &block, const Vector3f &position,
                                           int32_t shakeTicks) {
    ProjectileData &data = projectile.getProjectileData();
    data.mStuck = true;
    data.mStuckBlock = block;
    data.mStuckAt = position;
    data.mStuckTicks = 0;
    data.mDamageDone = false;
    data.mCritical = false;
    projectile.getFlags().set(ActorFlag::Critical, false);
    projectile.setPosition(position);
    projectile.setMotion(Vector3f());
    broadcastActorMove(projectile);
    if (shakeTicks <= 0)
        return;

    ActorEventPacket shake;
    shake.mRuntimeActorId = projectile.getRuntimeId();
    shake.mEventId = ACTOR_EVENT_SHAKE;
    shake.mEventData = shakeTicks;
    shake.mHasFirePosition = false;
    _sendToViewers(projectile, shake);
}

bool ServerNetworkHandler::_isInPickupReach(const ServerActor &projectile, const ServerPlayer &player) {
    if (!player.isSpawned() || player.isDead() || !player.sharesLevelWith(projectile) || player.isSpectator())
        return false;

    const Vector3f &position = projectile.getPosition();
    const AxisAlignedBB reach = boxOf(player).expand(PICKUP_REACH_XZ, PICKUP_REACH_Y, PICKUP_REACH_XZ);
    return position.x >= reach.mMinX && position.x <= reach.mMaxX && position.y >= reach.mMinY
           && position.y <= reach.mMaxY && position.z >= reach.mMinZ && position.z <= reach.mMaxZ;
}

void ServerNetworkHandler::_sendProjectileTaken(ServerActor &projectile, const ServerPlayer &player) {
    TakeItemActorPacket take;
    take.mItemRuntimeActorId = projectile.getRuntimeId();
    take.mRuntimeActorId = player.getRuntimeId();
    _sendToViewers(projectile, take);
}

// true once the planted projectile is gone: picked up or expired
bool ServerNetworkHandler::tickPlantedProjectile(ServerActor &projectile, Level &level) {
    ProjectileData &data = projectile.getProjectileData();
    // held still every tick: the game's release scales this zero motion by a random fifth, so it just drops
    projectile.setMotion(Vector3f());

    // the block went or no longer covers the point it struck: it falls again; an unloaded one holds it
    const Vector3i &block = data.mStuckBlock;
    const BlockState *state = level.peekBlockPtr(block.x, block.y, block.z);
    if (state != nullptr
        && !BlockShape::isPositionInside(*state, block.x, block.y, block.z, data.mStuckAt.x, data.mStuckAt.y,
                                         data.mStuckAt.z, &projectile)) {
        data.mStuck = false;
        return false;
    }

    if (++data.mStuckTicks >= STUCK_LIFETIME)
        return true;

    const auto take = [&](ServerPlayer &player) {
        // nothing to give outside creative: the arrow stays until it expires
        const bool creative = player.isCreative();
        if (!creative && (data.mPickupCreativeOnly || data.mPickupItem.isAir()))
            return false;

        if (!creative) {
            std::vector<int> touched;
            if (!player.getInventory().addItem(data.mPickupItem, touched))
                return false;
            for (int touchedSlot: touched)
                player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, touchedSlot);
        }

        _sendProjectileTaken(projectile, player);
        return true;
    };

    // a teleport or scale change between projectiles can put a new player in reach
    const Vector3f &position = projectile.getPosition();
    if (mPlayerIndexWalks == 0 && std::abs(position.x) <= WORLD_LIMIT && std::abs(position.z) <= WORLD_LIMIT) {
        if (mPlayerIndexBoundsChanged)
            mPlayerIndexDirty = true;
        _refreshPlayerIndex();
        const float radius = PICKUP_REACH_XZ + mPlayerIndexWidestBox;
        if (radius * 2.0f <= SWEEP_INDEX_SPAN) {
            ServerPlayer *candidate = nullptr;
            bool contested = false;
            forEachPlayerNear(position, radius, [&](ServerPlayer &player) {
                if (!contested && _isInPickupReach(projectile, player)) {
                    contested = candidate != nullptr;
                    candidate = &player;
                }
            });
            if (!contested)
                return candidate != nullptr && take(*candidate);
        }
    }

    // chunk order can differ from pickup order, including whose inventory fills first
    for (auto &entry: mPlayers) {
        if (_isInPickupReach(projectile, entry.second) && take(entry.second))
            return true;
    }
    return false;
}

// a loyal trident leaves the ground for its thrower, pulled harder by each level; true once it is back, or dropped
// because its thrower died
bool ServerNetworkHandler::_tickReturningProjectile(ServerActor &projectile) {
    ServerPlayer *thrower = nullptr;
    for (auto &entry: mPlayers) {
        if (entry.second.getUniqueId() == projectile.getOwnerUniqueId() && entry.second.isSpawned()
            && entry.second.sharesLevelWith(projectile))
            thrower = &entry.second;
    }
    if (thrower == nullptr)
        return false;
    if (thrower->isDead()) {
        dropProjectileItem(projectile, projectile.getPosition());
        return true;
    }

    ProjectileData &data = projectile.getProjectileData();
    if (data.mReturning && _isInPickupReach(projectile, *thrower)) {
        if (!thrower->isCreative())
            returnProjectileToOwner(*thrower, projectile);
        _sendProjectileTaken(projectile, *thrower);
        return true;
    }

    const float loyalty = (float) data.mLoyaltyLevel;
    const Vector3f eyes = thrower->getEyePosition();
    Vector3f position = projectile.getPosition();
    const Vector3f way(eyes.x - position.x, eyes.y - position.y, eyes.z - position.z);
    const float length = std::sqrt(way.x * way.x + way.y * way.y + way.z * way.z);
    const float pull = length < 0.0001f ? 0.0f : TRIDENT_RETURN_PULL * loyalty / length;
    const Vector3f motion = projectile.getMotion();
    position.y += way.y * TRIDENT_RETURN_LIFT * loyalty;
    projectile.setPosition(position);
    projectile.setMotion(Vector3f(motion.x * TRIDENT_RETURN_DRAG + way.x * pull,
                                  motion.y * TRIDENT_RETURN_DRAG + way.y * pull,
                                  motion.z * TRIDENT_RETURN_DRAG + way.z * pull));
    if (data.mReturnTicks++ == 0)
        playLevelSound(getLevelFor(projectile), LevelSoundEvent::TRIDENT_RETURN, thrower->getPosition());
    data.mReturning = true;
    data.mStuck = false;
    projectile.getFlags().set(ActorFlag::ReturnTrident, true);
    return false;
}

// by id: striking one can remove another
std::vector<int64_t> ServerNetworkHandler::_actorsOnWay(const ServerActor &projectile, const Vector3f &from,
                                                        const Vector3f &way, float margin) {
    const ProjectileComponent &settings = projectile.getProjectileComponent();
    const ProjectileData &data = settings.mData;
    const int64_t ownerId = projectile.getOwnerUniqueId();
    const Actor *shooter = getEntity(ownerId);
    const Actor *ownRoot = shooter == nullptr || data.mLeftOwner ? nullptr : &rootOf(*this, *shooter);

    const bool sparesPlayers = shooter != nullptr && shooter->isPlayer()
                               && !getWorldOf(getLevelFor(projectile)).getOverworld().getGameRules().getBool("pvp");

    const auto isPassedThrough = [&](const Actor &actor, const std::string &identifier) {
        if (sparesPlayers && actor.isPlayer() && actor.getUniqueId() != ownerId)
            return true;
        if (actor.getUniqueId() == ownerId && !data.mHitsOwner)
            return true;
        if (actor.getUniqueId() == data.mReflectedBy || (ownRoot != nullptr && &rootOf(*this, actor) == ownRoot))
            return true;
        const std::vector<std::string> &ignored = settings.mIgnoredEntities;
        return std::find(ignored.begin(), ignored.end(), identifier) != ignored.end();
    };

    std::vector<Met> met;
    const auto consider = [&](Actor &actor, const std::string &identifier) {
        const float at = entryOf(boxOf(actor).expand(margin, margin, margin), from, way);
        if (at >= 0.0f && !isPassedThrough(actor, identifier))
            met.push_back(Met{at, actor.getUniqueId()});
    };

    static const std::string PLAYER = "minecraft:player";
    const Vector3f middle(from.x + way.x * 0.5f, from.y + way.y * 0.5f, from.z + way.z * 0.5f);
    const float span = std::max(std::fabs(way.x), std::fabs(way.z)) * 0.5f + margin;
    const auto considerPlayer = [&](ServerPlayer &player) {
        if (player.isSpawned() && !player.isDead() && !player.isSpectator() && player.sharesLevelWith(projectile))
            consider(player, PLAYER);
    };
    const auto considerActor = [&](ServerActor &actor) {
        if (&actor != &projectile && actor.isAlive() && actor.sharesLevelWith(projectile) && canBeMet(actor))
            consider(actor, actor.getTypeId());
    };
    if (span * 2.0f <= SWEEP_INDEX_SPAN) {
        forEachPlayerNear(middle, span + WIDEST_PLAYER, considerPlayer);
        forEachActorNear(middle, span + getWidestActorHalfWidth(), considerActor);
    } else {
        for (auto &entry: mPlayers)
            considerPlayer(entry.second);
        for (auto &entry: mActors)
            considerActor(*entry.second);
    }

    std::stable_sort(met.begin(), met.end(), [](const Met &a, const Met &b) { return a.mAt < b.mAt; });
    std::vector<int64_t> uniqueIds;
    uniqueIds.reserve(met.size());
    for (const Met &entry: met)
        uniqueIds.push_back(entry.mUniqueId);
    return uniqueIds;
}

bool ServerNetworkHandler::_strikeBlock(ServerActor &projectile, Level &level, const BlockClipHit &blockHit,
                                        const Vector3f &from) {
    const int64_t projectileId = projectile.getUniqueId();
    const Vector3f motion = projectile.getMotion();
    const Vector3i block = blockHit.mBlock;
    if (!allowProjectileHit(*this, projectile, level, blockHit.mPosition, nullptr, &block))
        return true;
    if (getActor(projectileId) != &projectile)
        return false;

    ProjectileHit hit;
    hit.mPosition = blockHit.mPosition;
    hit.mBlock = blockHit;
    return mScriptEngine.onProjectileHit(projectile, level, hit, motion, [&] {
        const BlockState struck = level.getBlockState(block.x, block.y, block.z);
        // from where the projectile is, with the block it hit: wool takes it in
        level.postGameEvent(GameEvents::PROJECTILE_LAND, blockHit.mPosition, &projectile, &struck);
        const bool arrowLike = dynamic_cast<const ArrowActor *>(&projectile) != nullptr;
        if (!level.isSpawnProtected(block) && DetectorSystem::isTarget(struck))
            DetectorSystem::onTargetHit(*this, level, block, blockHit.mPosition, from, projectile, arrowLike);
        if (getActor(projectileId) != &projectile)
            return false;
        const Block *behavior = VanillaBlocks::fromIdentifier(struck.mName);
        if (behavior != nullptr && !level.isSpawnProtected(block)
            && behavior->onProjectileHit(*this, level, block, struck, projectile))
            return true;
        if (getActor(projectileId) != &projectile)
            return false;
        return ProjectileHitSystem::strike(*this, projectile, hit);
    });
}

bool ServerNetworkHandler::_strikeActor(ServerActor &projectile, Level &level, Actor &target,
                                        const Vector3f &position, const Vector3f &motion) {
    const int64_t projectileId = projectile.getUniqueId();
    const int64_t targetId = target.getUniqueId();
    if (!allowProjectileHit(*this, projectile, level, position, &target, nullptr))
        return true;
    if (getActor(projectileId) != &projectile || getEntity(targetId) != &target)
        return false;

    ProjectileHit hit;
    hit.mPosition = position;
    hit.mTarget = &target;
    return mScriptEngine.onProjectileHit(projectile, level, hit, motion,
                                         [&] { return ProjectileHitSystem::strike(*this, projectile, hit); });
}

bool ServerNetworkHandler::_tickProjectile(ServerActor &projectile, Level &level) {
    const int64_t projectileId = projectile.getUniqueId();
    // a callback of a hit can remove it
    const auto gone = [&] { return getActor(projectileId) != &projectile; };

    if (projectile.getProjectileData().mHeldAfterHit) {
        ProjectileHitSystem::explodeHeld(*this, projectile);
        return true;
    }

    if (projectile.getProjectileData().mWaitingHit.has_value()) {
        ProjectileData::WaitingHit &waiting = *projectile.getProjectileData().mWaitingHit;
        if (waiting.mTicks < REFLECTION_TICKS) {
            ++waiting.mTicks;
            return false;
        }
        const ProjectileData::WaitingHit hit = waiting;
        projectile.getProjectileData().mWaitingHit.reset();
        ServerPlayer *target = getPlayerByRuntimeId(hit.mTargetRuntimeId);
        if (target != nullptr && target->isSpawned() && !target->isDead() && target->sharesLevelWith(projectile)) {
            if (_strikeActor(projectile, level, *target, hit.mPosition, hit.mMotion))
                return true;
            if (gone())
                return false;
        }
        if (projectile.getProjectileData().mHeldAfterHit) {
            broadcastActorMove(projectile);
            return false;
        }
    }

    const float floorOfWorld = (float) level.getMinY() - VOID_DEPTH;
    {
        const ProjectileData &data = projectile.getProjectileData();
        const bool returns = data.mReturning || (data.mStuck && data.mStuckTicks >= TRIDENT_GROUND_TICKS)
                             || projectile.getPosition().y < floorOfWorld;
        if (data.mLoyaltyLevel > 0 && returns) {
            if (_tickReturningProjectile(projectile))
                return true;
        } else if (projectile.getPosition().y < floorOfWorld) {
            return true;
        }
    }
    if (projectile.getProjectileData().mStuck)
        return tickPlantedProjectile(projectile, level);

    // a definition-only projectile has no projectile class to steer it
    auto *steered = dynamic_cast<ProjectileActor *>(&projectile);
    const Vector3f from = projectile.getPosition();
    const Vector3i cell((int32_t) std::floor(from.x), (int32_t) std::floor(from.y), (int32_t) std::floor(from.z));
    // liquid_inertia replaces inertia when the tick starts in water
    const bool inWater = LiquidView(level.getBlockState(cell.x, cell.y, cell.z)).isWater()
                         || LiquidView(level.getBlockStateAtLayer(cell.x, cell.y, cell.z, 1)).isWater();

    // inertia and gravity wait for the move: a shot covers its full launch speed on its first tick
    const bool returning = projectile.getProjectileData().mReturning;
    Vector3f motion = projectile.getMotion();
    const bool drifting = returning || steered == nullptr || !steered->steer(*this, motion);
    projectile.setMotion(motion);
    projectile.getProjectileData().mMoveStart = from;

    const Vector3f to(from.x + motion.x, from.y + motion.y, from.z + motion.z);
    // a script or plugin impulse can make it non finite: no block or actor lookup survives that
    if (!std::isfinite(to.x) || !std::isfinite(to.y) || !std::isfinite(to.z))
        return true;

    if (!projectile.getProjectileData().mLeftOwner)
        projectile.getProjectileData().mLeftOwner = hasLeftOwner(*this, projectile);

    bool stopped = false;
    if (!returning) {
        // not kept past a strike, which can move the projectile to another world
        const ProjectileComponent &settings = projectile.getProjectileComponent();
        BlockClipHit blockHit;
        const bool struckBlock = BlockClip::clip(level, from, to, &projectile, blockHit, settings.mHitWater);
        const Vector3f &end = struckBlock ? blockHit.mPosition : to;
        const Vector3f way(end.x - from.x, end.y - from.y, end.z - from.z);
        const float margin = ProjectileActor::reachMargin(projectile);
        const bool several = settings.mMultipleTargets;
        const bool waits = settings.mReflectOnHurt;

        // a bolt of lightning is flagged as a projectile and meets nobody
        const bool strikes = steered != nullptr || settings.mOnHit != nullptr
                             || projectile.getDefinition() != nullptr;
        std::vector<int64_t> met;
        if (strikes && (several || !projectile.getProjectileData().mDamageDone))
            met = _actorsOnWay(projectile, from, way, margin);

        for (const int64_t metId: met) {
            Actor *target = getEntity(metId);
            if (target == nullptr || !target->isAlive())
                continue;
            const float at = entryOf(boxOf(*target).expand(margin, margin, margin), from, way);
            if (at < 0.0f)
                continue;
            const Vector3f contact(from.x + way.x * at, from.y + way.y * at, from.z + way.z * at);

            // the game asks the actor first: one that teleports out of the way lets the projectile fly on
            auto *struckActor = dynamic_cast<ServerActor *>(target);
            if (struckActor != nullptr && struckActor->dodgeProjectile(*this, projectile))
                break;

            if (waits && target->isPlayer()) {
                ProjectileData::WaitingHit waiting;
                waiting.mTargetRuntimeId = target->getRuntimeId();
                waiting.mPosition = contact;
                waiting.mMotion = motion;
                projectile.getProjectileData().mWaitingHit = waiting;
                if (several)
                    continue;
                break;
            }

            if (!several) {
                projectile.setPosition(contact);
                stopped = true;
            }
            if (struckActor != nullptr && ProjectileReflection::reflect(*this, level, projectile, *struckActor)) {
                projectile.getProjectileData().mReflectedBy = metId;
                // sent back, it stops where it met the entity whatever it can go through
                projectile.setPosition(contact);
                stopped = true;
                break;
            }
            if (_strikeActor(projectile, level, *target, contact, motion))
                return true;
            if (gone())
                return false;
            if (!several)
                break;
        }

        if (struckBlock && !stopped && !projectile.getProjectileData().mWaitingHit.has_value()) {
            projectile.setPosition(blockHit.mPosition);
            stopped = true;
            if (_strikeBlock(projectile, level, blockHit, from))
                return true;
            if (gone())
                return false;
        }
        if (projectile.getProjectileData().mHeldAfterHit) {
            broadcastActorMove(projectile);
            return false;
        }
        // planted: its place is already sent
        if (projectile.getProjectileData().mStuck)
            return false;
    }

    if (!stopped) {
        projectile.setPosition(to);
        if (steered != nullptr)
            steered->afterMove(*this);
    }

    const ProjectileComponent &settings = projectile.getProjectileComponent();
    const Vector3f startRotation = projectile.getRotation();
    motion = projectile.getMotion();
    if (returning) {
        // the shaft first, turned a little
        const Vector3f back = ProjectileSystem::face(
                startRotation, Vector3f(-motion.x, motion.y, -motion.z), TRIDENT_RETURN_TURN);
        projectile.setRotation(back);
        const float inertia = inWater ? settings.mLiquidInertia : settings.mInertia;
        projectile.setMotion(Vector3f(motion.x * inertia, motion.y * inertia, motion.z * inertia));
    } else if (drifting) {
        projectile.setRotation(ProjectileSystem::face(startRotation, motion));
        projectile.setMotion(ProjectileSystem::dragAndFall(motion, settings, inWater));
    } else {
        faceMotion(projectile, motion);
    }
    broadcastActorMove(projectile);

    const int32_t mostTicks = steered == nullptr ? MAX_LIFETIME : std::min(MAX_LIFETIME, steered->getMostTicks());
    return projectile.getLifetimeTicks() > mostTicks;
}
