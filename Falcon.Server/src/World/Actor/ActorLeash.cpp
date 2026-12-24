#include "World/Actor/ActorLeash.h"

#include "Core/Json/Json.h"
#include "Core/Math/VectorMath.h"
#include "Core/NBT/Tag.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/Definition/EntityEvents.h"
#include "World/Actor/Definition/EntityFilter.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/MovementConstants.h"
#include "World/Actor/Movement/MovementPhysics.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/RideSystem.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Item/ItemDurability.h"
#include "World/Level/Block/Block.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Level.h"
#include "World/Level/Storage/Loot/LootItems.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/EntityDataMap.h"

#include <cmath>
#include <memory>
#include <utility>
#include <vector>

namespace {
    const char *const TAG_LEASHER = "LeasherID";
    const char *const LEAD_ITEM = "minecraft:lead";
    // how far from the player a held lead may be to move to a leashable_to actor: the default break distance
    const float TIE_RADIUS = 12.0f;

    const int32_t LEASH_HOLDER_DATA_ID = 37;

    // leashable preset defaults, 1.26.52
    const float DEFAULT_SOFT_DISTANCE = 4.0f;
    const float DEFAULT_HARD_DISTANCE = 7.0f;
    const float DEFAULT_MAX_DISTANCE = 12.0f;

    const float FOLLOW_SPEED = 1.0f;
    const float REPATH_DISTANCE_SQUARED = 1.0f;
    const float BOUNCY_PULL = 0.2f;
    const float SPRING_HORIZONTAL = 0.8f;
    const float SPRING_VERTICAL = 0.2f;
    const float SPRING_TOWARDS_ONLY = 0.3f;
    const float VELOCITY_MATCH = 0.11f;
    const float MIN_DIRECTION_LENGTH = 0.0001f;
    const float SPIN_PER_TORQUE = 10.0f;
    const float MIN_SPIN = 0.00001f;
    const float SPIN_AIR_DRAG = 0.91f;
    const float SPIN_LIQUID_DRAG = 0.8f;
    // blocks around the actor that must be there before a holder nobody finds is given up
    const float SEARCH_MARGIN = 16.0f;
    // the actors of a chunk come after its blocks: a holder has that long to load
    const int32_t LOAD_TICKS = 100;
    const char *const SHEARS_ITEM = "minecraft:shears";
    const float DEGREES_TO_RADIANS = 0.017453292f;

    struct AttachPoint {
        float x;
        float y;
        float z;
    };

    // local attach points scaled by half extents: the mob's front for the dampened spring, its four lower
    // corners for the quad spring
    const AttachPoint DAMPENED_MOB_POINTS[] = {{0.0f, 0.0f, 1.0f}};
    const AttachPoint DAMPENED_HOLDER_POINTS[] = {{0.0f, 0.0f, 0.0f}};
    const AttachPoint QUAD_POINTS[] = {
            {-1.0f, 0.0f, 1.0f}, {-1.0f, 0.0f, -1.0f}, {1.0f, 0.0f, -1.0f}, {1.0f, 0.0f, 1.0f}};

    float numberOr(const json::Value *object, const char *key, float fallback) {
        const json::Value *value = object == nullptr ? nullptr : object->get(key);
        return value == nullptr ? fallback : (float) value->number(fallback);
    }

    struct Box {
        Vector3f mCenter;
        Vector3f mHalf;
        float mYaw;
    };

    Box boxOf(const Actor &actor, float width, float height, float yawAdjustment) {
        const Vector3f &position = actor.getPosition();
        return Box{Vector3f(position.x, position.y + height * 0.5f, position.z),
                   Vector3f(width * 0.5f, height * 0.5f, width * 0.5f), actor.getRotation().y - yawAdjustment};
    }

    Box boxOf(const Actor &actor, float yawAdjustment) {
        if (actor.isPlayer())
            return boxOf(actor, MovementPhysics::PLAYER_WIDTH, MovementPhysics::PLAYER_HEIGHT, yawAdjustment);

        const ActorSize size = static_cast<const ServerActor &>(actor).getSize();
        return boxOf(actor, size.mWidth, size.mHeight, yawAdjustment);
    }

    Vector3f worldPoint(const Box &box, const AttachPoint &point) {
        const float angle = box.mYaw * -DEGREES_TO_RADIANS;
        const float sine = std::sin(angle);
        const float cosine = std::cos(angle);
        const float localX = point.x * box.mHalf.x;
        const float localZ = point.z * box.mHalf.z;
        return Vector3f(box.mCenter.x + cosine * localX + sine * localZ, box.mCenter.y + point.y * box.mHalf.y,
                        box.mCenter.z + cosine * localZ - sine * localX);
    }

    bool surroundingsLoaded(Level &level, const ServerActor &actor) {
        const Vector3f &position = actor.getPosition();
        const auto chunkOf = [](float coordinate) { return (int32_t) std::floor(coordinate) >> 4; };
        for (int32_t x = chunkOf(position.x - SEARCH_MARGIN); x <= chunkOf(position.x + SEARCH_MARGIN); ++x) {
            for (int32_t z = chunkOf(position.z - SEARCH_MARGIN); z <= chunkOf(position.z + SEARCH_MARGIN); ++z) {
                if (!level.isChunkResident(x, z))
                    return false;
            }
        }
        return true;
    }

    bool carriesPlayer(ServerNetworkHandler &owner, const Actor &actor) {
        for (const int64_t passengerId: actor.getPassengers()) {
            const Actor *passenger = RideSystem::resolve(owner, passengerId);
            if (passenger != nullptr && passenger->isPlayer())
                return true;
        }
        return false;
    }

    Actor *findHolder(ServerNetworkHandler &owner, int64_t uniqueId) {
        Actor *holder = RideSystem::resolve(owner, uniqueId);
        if (const ServerPlayer *player = dynamic_cast<const ServerPlayer *>(holder))
            return player->isSpawned() && !player->isDead() ? holder : nullptr;
        return holder != nullptr && holder->isAlive() ? holder : nullptr;
    }
}

void ActorLeash::attach(ServerNetworkHandler &owner, ServerActor &actor, int64_t holderUniqueId) {
    mHolderId = holderUniqueId;
    Actor *holder = findHolder(owner, holderUniqueId);
    mHeldByActor = holder != nullptr && !holder->isPlayer();
    const ServerActor *holderActor = dynamic_cast<const ServerActor *>(holder);
    const json::Value *to = holderActor == nullptr ? nullptr : holderActor->getLeashableToComponent();
    const json::Value *removal = to == nullptr ? nullptr : to->get("unleash_on_removal");
    mKeptPastRemoval = removal != nullptr && !removal->boolean(true);
    mSpin = 0.0f;
    _sync(owner, actor);
    owner.playLevelSound(owner.getLevelFor(actor), "lead.leash", actor.getPosition(), actor.getIdentifier());

    const json::Value *leashable = actor.getLeashableComponent();
    if (MobActor *mob = dynamic_cast<MobActor *>(&actor); mob != nullptr && leashable != nullptr)
        EntityEvents::fireTrigger(owner, *mob, leashable->get("on_leash"), holder);
}

void ActorLeash::detach(ServerNetworkHandler &owner, ServerActor &actor, bool dropLead, bool byHand) {
    if (!isLeashed())
        return;

    Actor *holder = findHolder(owner, mHolderId);
    mHolderId = 0;
    mHeldByActor = false;
    mSpin = 0.0f;
    _sync(owner, actor);
    owner.playLevelSound(owner.getLevelFor(actor), byHand ? "lead.unleash" : "lead.break", actor.getPosition(),
                         actor.getIdentifier());
    MobActor *mob = dynamic_cast<MobActor *>(&actor);
    if (mob != nullptr)
        mob->getNavigation().stop(*mob);

    if (dropLead) {
        LootDrop drop;
        drop.mIdentifier = LEAD_ITEM;
        const ItemStack lead = LootItems::toItemStack(owner, drop);
        if (!lead.isAir())
            owner.dropItem(owner.getLevelFor(actor), actor.getPosition(), lead, ItemActorHandler::randomDropMotion(),
                           ItemActorHandler::DROP_PICKUP_DELAY);
    }

    const json::Value *leashable = actor.getLeashableComponent();
    if (mob != nullptr && leashable != nullptr)
        EntityEvents::fireTrigger(owner, *mob, leashable->get("on_unleash"), holder);
}

void ActorLeash::tick(ServerNetworkHandler &owner, ServerActor &actor) {
    if (!isLeashed())
        return;

    Actor *holder = findHolder(owner, mHolderId);
    MobActor *mob = dynamic_cast<MobActor *>(&actor);
    if (holder == nullptr) {
        if (mob != nullptr)
            mob->getNavigation().stop(*mob);
        // a player who joins or lies dead still holds it; one who left does not
        const bool gone = mHeldByActor ? !mKeptPastRemoval
                                       : actor.getLifetimeTicks() > LOAD_TICKS
                                                 && RideSystem::resolve(owner, mHolderId) == nullptr;
        if (gone && surroundingsLoaded(owner.getLevelFor(actor), actor))
            detach(owner, actor, true);
        return;
    }
    mHeldByActor = !holder->isPlayer();

    if (!holder->sharesLevelWith(actor) || actor.getLeashableComponent() == nullptr) {
        detach(owner, actor, true);
        return;
    }

    const Preset preset = _preset(owner, actor, *holder);
    const Box mobBox = boxOf(actor, 0.0f);
    const Box holderBox = boxOf(*holder, 0.0f);
    const float dx = holderBox.mCenter.x - mobBox.mCenter.x;
    const float dy = holderBox.mCenter.y - mobBox.mCenter.y;
    const float dz = holderBox.mCenter.z - mobBox.mCenter.z;
    const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (distance > preset.mMaxDistance) {
        detach(owner, actor, true);
        return;
    }

    // one that sits or that a player rides goes where it wants
    if ((mob != nullptr && mob->isSitting()) || carriesPlayer(owner, actor))
        return;

    if (distance > preset.mHardDistance && actor.isRiding())
        RideSystem::dismount(owner, actor, false);
    if (mob != nullptr && distance > preset.mSoftDistance) {
        if (distance <= preset.mHardDistance) {
            const Vector3f &target = holder->getPosition();
            const float moved = (target.x - mPathTarget.x) * (target.x - mPathTarget.x)
                                + (target.y - mPathTarget.y) * (target.y - mPathTarget.y)
                                + (target.z - mPathTarget.z) * (target.z - mPathTarget.z);
            // re-pathing every tick restarts the search and stalls the mob
            if (mob->getNavigation().isDone() || moved > REPATH_DISTANCE_SQUARED) {
                mPathTarget = target;
                mob->getNavigation().moveTo(target, FOLLOW_SPEED);
            }
        } else
            mob->getNavigation().stop(*mob);
    }

    _pull(actor, *holder, preset, distance);
    if (preset.mSpringType != SpringType::Bouncy)
        _spin(owner.getLevelFor(actor), actor);
}

bool ActorLeash::_canCut(ServerNetworkHandler &owner, const ServerPlayer &player, const ServerActor &actor) const {
    if (!isLeashed())
        return false;
    const json::Value *leashable = actor.getLeashableComponent();
    const json::Value *cut = leashable == nullptr ? nullptr : leashable->get("can_be_cut");
    if (leashable == nullptr || (cut != nullptr && !cut->boolean(true)))
        return false;

    const Actor *holder = RideSystem::resolve(owner, mHolderId);
    return holder == nullptr || !holder->isPlayer() || holder->getUniqueId() == player.getUniqueId();
}

bool ActorLeash::cutLeads(ServerNetworkHandler &owner, ServerPlayer &player, ServerActor &target) {
    ItemStack held = player.getInventory().getItemInHand();
    if (held.mDefinition == nullptr || held.mDefinition->getIdentifier() != SHEARS_ITEM)
        return false;

    std::vector<ServerActor *> cut;
    if (const ActorLeash *leash = target.getActorLeash(); leash != nullptr && leash->_canCut(owner, player, target))
        cut.push_back(&target);
    owner.forEachActorNear(target.getPosition(), SEARCH_MARGIN, [&](ServerActor &actor) {
        const ActorLeash *leash = actor.getActorLeash();
        if (&actor != &target && leash != nullptr && leash->getHolderId() == target.getUniqueId()
            && leash->_canCut(owner, player, actor))
            cut.push_back(&actor);
    });
    if (cut.empty())
        return false;

    for (ServerActor *actor: cut)
        actor->getActorLeash()->detach(owner, *actor, true);
    if (!player.isCreative()) {
        ItemDurability::apply(&player, held, 1);
        player.getInventory().setItemInHand(std::move(held));
        player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory,
                                              player.getInventory().getSelectedSlot());
    }
    return true;
}

bool ActorLeash::tieHeldLeads(ServerNetworkHandler &owner, ServerPlayer &player, ServerActor &holder) {
    if (holder.getLeashableToComponent() == nullptr)
        return false;

    std::vector<ServerActor *> led;
    owner.forEachActorNear(player.getPosition(), TIE_RADIUS, [&](ServerActor &actor) {
        const ActorLeash *leash = actor.getActorLeash();
        if (&actor != &holder && leash != nullptr && leash->getHolderId() == player.getUniqueId()
            && actor.sharesLevelWith(player))
            led.push_back(&actor);
    });
    // a holder tied to the player keeps its own lead: it would hold itself
    for (ServerActor *actor: led)
        actor->getActorLeash()->attach(owner, *actor, holder.getUniqueId());
    return !led.empty();
}

ActorLeash::Preset ActorLeash::_preset(ServerNetworkHandler &owner, ServerActor &actor, Actor &holder) const {
    Preset preset{DEFAULT_SOFT_DISTANCE, DEFAULT_HARD_DISTANCE, DEFAULT_MAX_DISTANCE, SpringType::Dampened, 0.0f};

    const json::Value *leashable = actor.getLeashableComponent();
    const json::Value *presets = leashable == nullptr ? nullptr : leashable->get("presets");
    if (presets == nullptr || !presets->isArray())
        return preset;

    for (const std::unique_ptr<json::Value> &entry: presets->mArray) {
        const json::Value *filter = entry->get("filter");
        if (filter != nullptr && !EntityFilter::test(*filter, owner, actor, &holder))
            continue;

        preset.mSoftDistance = numberOr(entry.get(), "soft_distance", preset.mSoftDistance);
        preset.mHardDistance = numberOr(entry.get(), "hard_distance", preset.mHardDistance);
        preset.mMaxDistance = numberOr(entry.get(), "max_distance", preset.mMaxDistance);
        preset.mRotationAdjustment = numberOr(entry.get(), "rotation_adjustment", 0.0f);

        const json::Value *spring = entry->get("spring_type");
        const std::string springName = spring == nullptr ? std::string() : spring->string();
        if (springName == "bouncy")
            preset.mSpringType = SpringType::Bouncy;
        else if (springName == "quad_dampened")
            preset.mSpringType = SpringType::QuadDampened;
        else if (springName == "dampened")
            preset.mSpringType = SpringType::Dampened;
        return preset;
    }
    return preset;
}

void ActorLeash::_pull(ServerActor &actor, const Actor &holder, const Preset &preset, float distance) {
    Vector3f motion = actor.getMotion();

    if (preset.mSpringType == SpringType::Bouncy) {
        if (distance <= preset.mHardDistance || distance <= 0.0f)
            return;

        const Box mobBox = boxOf(actor, 0.0f);
        const Box holderBox = boxOf(holder, 0.0f);
        motion.x += (holderBox.mCenter.x - mobBox.mCenter.x) / distance * BOUNCY_PULL;
        motion.y += (holderBox.mCenter.y - mobBox.mCenter.y) / distance * BOUNCY_PULL;
        motion.z += (holderBox.mCenter.z - mobBox.mCenter.z) / distance * BOUNCY_PULL;
        actor.setMotion(motion);
        return;
    }

    const bool quad = preset.mSpringType == SpringType::QuadDampened;
    const AttachPoint *mobPoints = quad ? QUAD_POINTS : DAMPENED_MOB_POINTS;
    const AttachPoint *holderPoints = quad ? QUAD_POINTS : DAMPENED_HOLDER_POINTS;
    const size_t count = quad ? 4 : 1;

    const Box mobBox = boxOf(actor, preset.mRotationAdjustment);
    const Box holderBox = boxOf(holder, 0.0f);

    Vector3f force(0.0f, 0.0f, 0.0f);
    float torque = 0.0f;
    for (size_t index = 0; index < count; ++index) {
        const Vector3f from = worldPoint(mobBox, mobPoints[index]);
        const Vector3f to = worldPoint(holderBox, holderPoints[index]);
        const float fx = to.x - from.x;
        const float fy = to.y - from.y;
        const float fz = to.z - from.z;
        const float length = std::sqrt(fx * fx + fy * fy + fz * fz);
        if (length < preset.mHardDistance || length < MIN_DIRECTION_LENGTH)
            continue;

        const float stretch = length - preset.mHardDistance;
        Vector3f pull(fx / length * stretch, fy / length * stretch, fz / length * stretch);
        torque += (from.z - mobBox.mCenter.z) * pull.x - (from.x - mobBox.mCenter.x) * pull.z;
        // full pull only while the mob moves away; softened otherwise
        if (pull.x * motion.x + pull.y * motion.y + pull.z * motion.z >= 0.0f)
            pull = Vector3f(pull.x * SPRING_TOWARDS_ONLY, pull.y * SPRING_TOWARDS_ONLY, pull.z * SPRING_TOWARDS_ONLY);
        force = Vector3f(force.x + pull.x, force.y + pull.y, force.z + pull.z);
    }

    if (force.x == 0.0f && force.y == 0.0f && force.z == 0.0f)
        return;

    const float average = 1.0f / (float) count;
    mSpin += torque * average * SPIN_PER_TORQUE;
    const Vector3f &holderMotion = holder.getMotion();
    motion.x += force.x * average * SPRING_HORIZONTAL + (holderMotion.x - motion.x) * VELOCITY_MATCH;
    motion.y += force.y * average * SPRING_VERTICAL + (holderMotion.y - motion.y) * VELOCITY_MATCH;
    motion.z += force.z * average * SPRING_HORIZONTAL + (holderMotion.z - motion.z) * VELOCITY_MATCH;
    actor.setMotion(motion);
}

void ActorLeash::_spin(Level &level, ServerActor &actor) {
    if (std::fabs(mSpin) <= MIN_SPIN) {
        mSpin = 0.0f;
        return;
    }

    const Vector3f rotation = actor.getRotation();
    actor.setRotation(Vector3f(rotation.x, VectorMath::wrapDegrees(rotation.y - mSpin),
                               VectorMath::wrapDegrees(rotation.z - mSpin)));

    const Vector3f &position = actor.getPosition();
    const LiquidContact liquid = LiquidBlocksFetch::at(level, position);
    float drag = SPIN_AIR_DRAG;
    if (actor.isOnGround()) {
        const Block *ground = MovementPhysics::blockAt(level, position.x, position.y - MovementPhysics::GROUND_PROBE_DEPTH,
                                                       position.z);
        drag *= ground == nullptr ? 1.0f : ground->getFrictionFactor();
    } else if (liquid.water || liquid.lava) {
        drag = SPIN_LIQUID_DRAG;
    }
    mSpin *= drag;
}

void ActorLeash::_sync(ServerNetworkHandler &owner, ServerActor &actor) {
    actor.getFlags().set(ActorFlag::Leashed, isLeashed());
    owner.syncActorFlags(actor);

    EntityDataEntry entry;
    entry.mId = LEASH_HOLDER_DATA_ID;
    entry.mFormat = EntityDataFormat::Long;
    entry.mLongValue = isLeashed() ? mHolderId : -1;

    EntityDataMap metadata;
    metadata.mEntries.push_back(entry);
    owner.sendActorMetadata(actor, metadata);
}

void ActorLeash::appendSpawnMetadata(EntityDataMap &metadata) const {
    if (!isLeashed())
        return;

    EntityDataEntry entry;
    entry.mId = LEASH_HOLDER_DATA_ID;
    entry.mFormat = EntityDataFormat::Long;
    entry.mLongValue = mHolderId;
    metadata.mEntries.push_back(entry);
}

void ActorLeash::saveNbt(Tag &data) const {
    if (isLeashed())
        data.putLong(TAG_LEASHER, mHolderId);
}

void ActorLeash::loadNbt(const Tag &data) {
    mHolderId = data.getLong(TAG_LEASHER, 0);
}
