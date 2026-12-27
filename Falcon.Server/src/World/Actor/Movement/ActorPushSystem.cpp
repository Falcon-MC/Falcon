#include "World/Actor/Movement/ActorPushSystem.h"

#include "World/Actor/Component/ActorKindComponents.h"
#include "World/Actor/Component/StateVectorComponent.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Misc/PaintingActor.h"
#include "World/Actor/Movement/PushableByEntity.h"
#include "World/Actor/Component/PushActorsRequestComponent.h"
#include "World/Actor/ServerActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/StartGameTypes.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <cmath>
#include <utility>
#include <limits>
#include <vector>

namespace {
    const float PLAYER_WIDTH = 0.6f;
    const float PLAYER_HEIGHT = 1.8f;
    const float PUSH_STRENGTH = 0.2f * 0.32f;
    // wide enough for the widest box (ender dragon) to reach the pushed actor
    const float PUSH_SEARCH_RADIUS = 16.0f;
    const float PUSH_SEARCH_MARGIN = 0.5f;
    const float UNSET = -std::numeric_limits<float>::infinity();

    const float ORDINARY_PUSH_SEARCH_EXPANSION = 0.2f;

    bool usesDefaultMobPush(const MobActor &mob) {
        return !mob.isDrawnByPlugin() && mob.getPushPresets().mUsesOrdinaryFallback;
    }

    AxisAlignedBB boxAround(const Vector3f &position, float width, float height) {
        const float half = width * 0.5f;
        return AxisAlignedBB(position.x - half, position.y, position.z - half, position.x + half, position.y + height,
                             position.z + half);
    }

    AxisAlignedBB scaledActorBounds(const ServerActor &actor, const Vector3f &position, ActorSize size) {
        const float scale = actor.getCollisionScale();
        const Vector3f stretch = actor.getBoxStretch();
        return boxAround(position, size.mWidth * scale, size.mHeight * scale)
                .addCoord(stretch.x, stretch.y, stretch.z);
    }

    AxisAlignedBB serverActorBounds(const ServerActor &actor, bool painting, const Vector3f &position) {
        if (painting)
            return static_cast<const PaintingActor &>(actor).getPaintingBounds();
        return scaledActorBounds(actor, position, actor.getSize());
    }

    ServerActor *resolveContact(ServerNetworkHandler &owner, int64_t uniqueId, const entt::registry *registry,
                                entt::entity expected, DimensionType dimension) {
        auto *actor = owner.getActor(uniqueId);
        if (actor == nullptr || !actor->isAlive() || actor->isExpired())
            return nullptr;

        const auto entity = actor->getLevelEntity();
        return entity.registry() == registry && entity.entity() == expected && entity
                               && actor->getDimension() == dimension
                       ? actor : nullptr;
    }

    void addHorizontalPush(Actor &actor, float x, float z) {
        Vector3f motion = actor.getMotion();
        motion.x += x;
        motion.z += z;
        actor.setMotion(motion);
    }

    std::optional<Vector3f> defaultPairImpulse(const Vector3f &from, const AxisAlignedBB &fromBox,
                                               const MobActor &receiver) {
        if (receiver.isRiding() || !receiver.isPushable() || !usesDefaultMobPush(receiver)
            || !fromBox.intersectsWith(ActorPushSystem::boundingBoxOf(receiver), 0.0f))
            return std::nullopt;

        const Vector3f &to = receiver.getPosition();
        return PushableByEntity::defaultImpulse(from.x - to.x, from.z - to.z, receiver.getPushThrough());
    }

    MobActor *applyDefaultPair(ServerNetworkHandler &owner, MobActor &initiator, MobActor &receiver) {
        if (initiator.isRiding() || !usesDefaultMobPush(initiator))
            return &initiator;

        const auto push = defaultPairImpulse(initiator.getPosition(), ActorPushSystem::boundingBoxOf(initiator),
                                             receiver);
        if (!push)
            return &initiator;

        const auto initiatingEntity = initiator.getLevelEntity();
        const auto receivingEntity = receiver.getLevelEntity();
        const DimensionType dimension = initiator.getDimension();
        const int64_t initiatingId = initiator.getUniqueId();
        const int64_t receivingId = receiver.getUniqueId();
        addHorizontalPush(receiver, -push->x, -push->z);
        receiver.onPushedBy(owner, initiatingId);

        // either actor can leave the level during the receiving actor's callback
        const auto resolveInitiator = [&] {
            return static_cast<MobActor *>(resolveContact(owner, initiatingId, initiatingEntity.registry(),
                                                         initiatingEntity.entity(), dimension));
        };
        auto *mob = resolveInitiator();
        if (mob == nullptr
            || resolveContact(owner, receivingId, receivingEntity.registry(), receivingEntity.entity(), dimension)
                       == nullptr
            || mob->isRiding() || !mob->isPushable() || !usesDefaultMobPush(*mob))
            return mob;

        addHorizontalPush(*mob, push->x, push->z);
        mob->onPushedBy(owner, receivingId);
        return resolveInitiator();
    }
}

struct ActorPushSystem::Contact {
    int64_t mUniqueId;
    entt::entity mEntity = entt::null;
};

AxisAlignedBB ActorPushSystem::boundingBoxOf(const ServerActor &actor) {
    return serverActorBounds(actor, actor.hasKind<PaintingFlagComponent>(), actor.getPosition());
}

AxisAlignedBB ActorPushSystem::boundingBoxOf(const Actor &actor) {
    // players and item actors are the only actors that are not server actors
    if (actor.hasKind<PlayerComponent>() || actor.hasKind<ItemActorFlagComponent>())
        return boxAround(actor.getPosition(), PLAYER_WIDTH, PLAYER_HEIGHT);

    return boundingBoxOf(static_cast<const ServerActor &>(actor));
}

AxisAlignedBB ActorPushSystem::shownBoxOf(const Actor &actor) {
    if (!actor.isPlayer())
        return boundingBoxOf(actor);
    return boxAround(static_cast<const ServerPlayer &>(actor).getShownPosition(), PLAYER_WIDTH, PLAYER_HEIGHT);
}

Vector3f ActorPushSystem::computePush(ServerNetworkHandler &owner, ServerActor &actor, const Vector3f &motion) {
    return _computePush(owner, actor, motion, nullptr);
}

void ActorPushSystem::applyAfterMove(ServerNetworkHandler &owner, MobActor &actor) {
    const auto entity = actor.getLevelEntity();
    if (!entity || actor.isRiding() || !actor.getPhysics().mPushable || !actor.getPushPresets().mPresets.empty())
        return;

    const int64_t uniqueId = actor.getUniqueId();
    const DimensionType dimension = actor.getDimension();
    std::vector<Contact> contacts;
    // a committed box takes no predicted displacement; the impulse feeds the next move
    const Vector3f push = _computePush(owner, actor, Vector3f(0.0f, 0.0f, 0.0f), &contacts);
    // a warden, a bat or a vex pushes and feels who touches it, but has no minecraft:pushable_by_entity to move it
    if ((push.x != 0.0f || push.z != 0.0f) && actor.getPushPresets().mComponent != nullptr)
        addHorizontalPush(actor, push.x, push.z);

    MobActor *initiator = &actor;
    for (const Contact &contact: contacts) {
        if (contact.mEntity == entt::null) {
            initiator->onPushedBy(owner, contact.mUniqueId);
            initiator = static_cast<MobActor *>(
                    resolveContact(owner, uniqueId, entity.registry(), entity.entity(), dimension));
        } else if (auto *other = resolveContact(owner, contact.mUniqueId, entity.registry(), contact.mEntity,
                                                dimension)) {
            // each mob request owns its own pair call, including the reverse of an earlier request
            initiator = applyDefaultPair(owner, *initiator, static_cast<MobActor &>(*other));
        }

        if (initiator == nullptr)
            return;
    }
}

bool ActorPushSystem::hasPlayerPushRequest(const ServerNetworkHandler &owner, const ServerPlayer &player) {
    const auto entity = player.getLevelEntity();
    if (!entity || !player.isSpawned() || player.isDead() || player.isSpectator() || player.isRiding()
        || player.isAwaitingDimensionAck() || player.isAwaitingTeleport())
        return false;

    const auto *request = entity.try_get<PushActorsRequestComponent>();
    return request != nullptr && request->mTick == owner.getCurrentTick() && request->mPosition == player.getPosition();
}

void ActorPushSystem::applyAfterPlayerMove(ServerNetworkHandler &owner, ServerPlayer &player) {
    const auto entity = std::as_const(player).getLevelEntity();
    const auto id = player.getNetworkIdentifier();
    const int64_t uniqueId = player.getUniqueId();
    const Vector3f position = player.getPosition();
    const float width = player.getBodyWidth();
    const auto box = boxAround(position, width, player.getBodyHeight());
    const float radius = std::min(PUSH_SEARCH_RADIUS, width * 0.5f + owner.getWidestActorHalfWidth()
                                                      + PUSH_SEARCH_MARGIN);
    owner.forEachActorNear(position, radius, [&](ServerActor &other) {
        const auto candidate = other.getLevelEntity();
        if (!candidate || candidate.registry() != entity.registry() || !other.sharesLevelWith(player)
            || !candidate.all_of<MobFlagComponent>() || !other.isAlive() || other.isExpired())
            return;

        auto &mob = static_cast<MobActor &>(other);
        const auto push = defaultPairImpulse(position, box, mob);
        if (!push)
            return;

        // a receiver callback can invalidate the player before the next contact
        const auto found = owner.getPlayers().find(id);
        if (found == owner.getPlayers().end() || found->second.getUniqueId() != uniqueId
            || std::as_const(found->second).getLevelEntity() != entity || !mob.sharesLevelWith(found->second)
            || !hasPlayerPushRequest(owner, found->second))
            return;

        addHorizontalPush(mob, -push->x, -push->z);
        mob.onPushedBy(owner, uniqueId);
    });
}

Vector3f ActorPushSystem::_computePush(ServerNetworkHandler &owner, ServerActor &actor, const Vector3f &offset,
                                      std::vector<Contact> *pendingContacts) {
    const entt::const_handle entity = std::as_const(actor).getLevelEntity();
    const entt::registry *registry = entity.registry();
    const auto *paintings = registry == nullptr ? nullptr : registry->storage<PaintingFlagComponent>();
    const auto *mobs = registry == nullptr ? nullptr : registry->storage<MobFlagComponent>();
    const Vector3f position = actor.getPosition();
    const bool isPainting = registry == nullptr ? actor.hasKind<PaintingFlagComponent>()
                                                 : paintings != nullptr && paintings->contains(entity.entity());
    const AxisAlignedBB self = serverActorBounds(actor, isPainting, position).offset(offset.x, offset.y, offset.z);
    const bool isMob = registry == nullptr ? actor.hasKind<MobFlagComponent>()
                                            : mobs != nullptr && mobs->contains(entity.entity());
    const MobActor *mob = isMob ? &static_cast<const MobActor &>(actor) : nullptr;
    // detached actors still use logical level ids
    const auto sharesLevel = [&](const Actor &other, const entt::const_handle &candidate) {
        return (registry == nullptr || candidate.registry() == nullptr || registry == candidate.registry())
               && other.sharesLevelWith(actor);
    };
    const PushableByEntityPresets *presets = mob == nullptr || pendingContacts != nullptr
                                                   ? nullptr : &mob->getPushPresets();
    if (presets != nullptr && presets->mPresets.empty())
        presets = nullptr;
    const float reach = presets == nullptr ? 0.0f : presets->mReach;
    const bool defaultMobPush = pendingContacts != nullptr && mob != nullptr && usesDefaultMobPush(*mob);
    const AxisAlignedBB expanded = defaultMobPush
            ? self.expand(ORDINARY_PUSH_SEARCH_EXPANSION, 0.0f, ORDINARY_PUSH_SEARCH_EXPANSION) : self;

    float positiveX = UNSET;
    float negativeX = UNSET;
    float positiveZ = UNSET;
    float negativeZ = UNSET;
    bool touched = false;
    Vector3f kick(0.0f, 0.0f, 0.0f);
    std::vector<Contact> pushers;

    // the box or the ball reach first: the presets' filters only run for a pusher in contact
    const auto inContact = [&](const Vector3f &pusherPosition, const AxisAlignedBB &box, float width) {
        if (box.intersectsWith(self))
            return true;
        if (reach <= 0.0f)
            return false;
        const float dx = pusherPosition.x - position.x;
        const float dz = pusherPosition.z - position.z;
        const float limit = reach + width * 0.5f;
        return dx * dx + dz * dz <= limit * limit;
    };

    const auto pushBy = [&](const Actor &pusher, const Vector3f &pusherPosition, const AxisAlignedBB &box, float width,
                            const Vector3f &velocity) {
        const bool overlaps = box.intersectsWith(self);
        const PushableByEntityPreset *preset = presets == nullptr
                                                       ? nullptr
                                                       : PushableByEntity::findPreset(owner, *mob, *presets, pusher);
        // push_mode none leaves without pushing
        if (preset != nullptr && preset->mMode == PushMode::None)
            return;

        if (preset != nullptr && preset->mMode == PushMode::Ball) {
            const float offsetX = pusherPosition.x - position.x;
            const float offsetZ = pusherPosition.z - position.z;
            if ((preset->mRequireCollisionOverlap && !overlaps)
                || !PushableByEntity::inReach(*preset, offsetX, offsetZ, width))
                return;

            const float speed = std::sqrt(velocity.x * velocity.x + velocity.y * velocity.y + velocity.z * velocity.z);
            const Vector3f added = PushableByEntity::kick(*preset, offsetX, offsetZ, speed, actor.isOnGround());
            kick = Vector3f(kick.x + added.x, kick.y + added.y, kick.z + added.z);
            _playKickSound(owner, actor, *preset, added);
            return;
        }

        if (!overlaps)
            return;

        _accumulate(self, box, positiveX, negativeX, positiveZ, negativeZ);
        touched = true;
        pushers.push_back({pusher.getUniqueId()});
    };

    // box test before the virtual checks: getPhysics() on a mob resolves several definition components,
    // keep it out of the pair loop
    // no farther than a pusher can touch from: its own half width past this box, or the ball reach
    const float selfReach = std::max(std::max(self.mMaxX - self.mMinX, self.mMaxZ - self.mMinZ) * 0.5f
                                             + std::max(std::fabs(offset.x), std::fabs(offset.z)),
                                     reach);
    const float searchRadius = std::min(PUSH_SEARCH_RADIUS,
                                        selfReach + owner.getWidestActorHalfWidth() + PUSH_SEARCH_MARGIN);
    owner.forEachActorNear(position, searchRadius, [&](const ServerActor &other) {
        if (&other == &actor)
            return;

        // paintings cannot push, so their wall-mounted bounds are never needed here
        const ActorSize size = other.getSize();
        const Vector3f &otherPosition = other.getPosition();
        const AxisAlignedBB box = scaledActorBounds(other, otherPosition, size);
        if (reach <= 0.0f) {
            const bool outsideX = box.mMaxX <= expanded.mMinX || box.mMinX >= expanded.mMaxX;
            const bool outsideZ = box.mMaxZ <= expanded.mMinZ || box.mMinZ >= expanded.mMaxZ;
            if (outsideX || outsideZ)
                return;
        }
        if (defaultMobPush && !expanded.intersectsWith(box, 0.0f))
            return;

        if (other.isProjectile())
            return;
        const entt::const_handle candidate = other.getLevelEntity();
        if (!sharesLevel(other, candidate))
            return;

        if (defaultMobPush && candidate.registry() == registry && mobs != nullptr && mobs->contains(candidate.entity())
            && usesDefaultMobPush(static_cast<const MobActor &>(other))) {
            if (!actor.isRiding() && !other.isRiding() && other.isAlive() && !other.isExpired() && other.isPushable())
                pushers.push_back({other.getUniqueId(), candidate.entity()});
            return;
        }

        const float width = size.mWidth;
        if (!inContact(otherPosition, box, width) || !other.isAlive() || !other.isPushable())
            return;

        pushBy(other, otherPosition, box, width, other.getMotion());
    });

    owner.forEachPlayerNear(position, selfReach + PLAYER_WIDTH + PUSH_SEARCH_MARGIN, [&](const ServerPlayer &player) {
        if (!player.isSpawned() || player.isDead()
            || (defaultMobPush && hasPlayerPushRequest(owner, player)))
            return;

        const entt::const_handle candidate = player.getLevelEntity();
        if (!sharesLevel(player, candidate) || player.isSpectator())
            return;

        const Vector3f &playerPosition = player.getPosition();
        const AxisAlignedBB box = boxAround(playerPosition, PLAYER_WIDTH, PLAYER_HEIGHT);
        if (!inContact(playerPosition, box, PLAYER_WIDTH))
            return;

        pushBy(player, playerPosition, box, PLAYER_WIDTH, player.getMotion());
    });

    // told after the walk: a reaction may add or remove actors
    if (pendingContacts != nullptr) {
        *pendingContacts = std::move(pushers);
    } else {
        for (const Contact &contact: pushers)
            actor.onPushedBy(owner, contact.mUniqueId);
    }
    if (!touched)
        return kick;

    const float resultX = (positiveX == UNSET ? 0.0f : positiveX) - (negativeX == UNSET ? 0.0f : negativeX);
    const float resultZ = (positiveZ == UNSET ? 0.0f : positiveZ) - (negativeZ == UNSET ? 0.0f : negativeZ);
    const float length = std::sqrt(resultX * resultX + resultZ * resultZ);
    if (!(length > 0.0f))
        return kick;

    return Vector3f(kick.x - resultX / length * PUSH_STRENGTH, kick.y, kick.z - resultZ / length * PUSH_STRENGTH);
}

void ActorPushSystem::_playKickSound(ServerNetworkHandler &owner, ServerActor &actor,
                                     const PushableByEntityPreset &preset, const Vector3f &kick) {
    // the sound has its own cooldown and needs a strong enough kick
    if (!preset.mPlaySound)
        return;

    const int64_t tick = owner.getCurrentTick();
    const float impulse = kick.x * kick.x + kick.y * kick.y + kick.z * kick.z;
    if (tick - actor.getPushSoundTick() < preset.mSoundCooldownTicks
        || impulse < preset.mSoundImpulseThreshold * preset.mSoundImpulseThreshold)
        return;

    const Vector3f position = actor.getPosition();
    owner.playLevelSound(owner.getLevelFor(actor), PushableByEntity::KICK_SOUND,
                         Vector3f(position.x, position.y + actor.getSize().mHeight * 0.5f, position.z),
                         actor.getIdentifier());
    actor.setPushSoundTick(tick);
}

void ActorPushSystem::_accumulate(const AxisAlignedBB &self, const AxisAlignedBB &other, float &positiveX,
                                  float &negativeX, float &positiveZ, float &negativeZ) {
    const float selfWidthX = self.mMaxX - self.mMinX;
    const float selfWidthZ = self.mMaxZ - self.mMinZ;
    const float centerX = (other.mMaxX + other.mMinX - self.mMaxX - self.mMinX) * 0.5f;
    const float centerZ = (other.mMaxZ + other.mMinZ - self.mMaxZ - self.mMinZ) * 0.5f;

    if (centerX > 0.0f) {
        const float value = (other.mMaxX - other.mMinX) + selfWidthX * 0.5f - centerX;
        if (value > positiveX)
            positiveX = value;
    } else {
        const float value = (other.mMaxX - other.mMinX) + selfWidthX * 0.5f + centerX;
        if (value > negativeX)
            negativeX = value;
    }

    if (centerZ > 0.0f) {
        const float value = (other.mMaxZ - other.mMinZ) + selfWidthZ * 0.5f - centerZ;
        if (value > positiveZ)
            positiveZ = value;
    } else {
        const float value = (other.mMaxZ - other.mMinZ) + selfWidthZ * 0.5f + centerZ;
        if (value > negativeZ)
            negativeZ = value;
    }
}
