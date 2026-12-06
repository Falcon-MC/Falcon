#include "World/Actor/Misc/BalloonActor.h"

#include "Core/Json/Json.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/ActorClassRegistry.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/SizedActor.h"
#include "World/Level/Level.h"

#include <algorithm>
#include <cmath>

FALCON_REGISTER_ACTOR(BalloonActor, BalloonActor::IDENTIFIER);

namespace {
    const char *const BALLOONABLE = "minecraft:balloonable";
    const char *const KNOT = "minecraft:leash_knot";
    const char *const TAG_ANCHOR = "BalloonAnchor";
    const char *const TAG_KNOT = "BalloonKnot";
    const char *const TAG_COLOR = "Color";
    // the client draws the string from the balloon to this actor
    const int32_t BALLOON_ANCHOR_DATA_ID = 85;
    // minecraft:balloonable's defaults, as the game parses them
    const float DEFAULT_SOFT_DISTANCE = 2.0f;
    const float DEFAULT_MAX_DISTANCE = 10.0f;
    const float DEFAULT_MASS = 1.0f;
    const float DEFAULT_LIFT = 1.6f;
    // a heavy anchor yanked on tying, then let go after a fall this long
    const float HEAVY_YANK = 0.2f;
    const float HEAVY_FALL = 16.0f;

    float number(const json::Value *component, const char *key, float fallback) {
        const json::Value *value = component == nullptr ? nullptr : component->get(key);
        return value != nullptr && value->isNumber() ? (float) value->mNumber : fallback;
    }

    // the minecraft:balloon lift_force's upward part, per tick
    float riseSpeed() {
        const json::Value *definition = EntityDefinitions::find(BalloonActor::IDENTIFIER);
        const json::Value *components = definition == nullptr ? nullptr : definition->get("components");
        const json::Value *balloon = components == nullptr ? nullptr : components->get("minecraft:balloon");
        const json::Value *force = balloon == nullptr ? nullptr : balloon->get("lift_force");
        const float lift = force != nullptr && force->isArray() && force->mArray.size() == 3
                                   ? (float) force->mArray[1]->number(DEFAULT_LIFT)
                                   : DEFAULT_LIFT;
        return lift / 20.0f;
    }

    bool blockedAbove(Level &level, const Vector3f &position) {
        const float half = BalloonActor::SIZE * 0.5f;
        const AxisAlignedBB box(position.x - half, position.y + BalloonActor::SIZE, position.z - half,
                                position.x + half, position.y + BalloonActor::SIZE + 0.05f, position.z + half);
        return !level.getCollisionBoxes(box).empty();
    }

    // the knot a fence holds its balloon by
    class LeashKnotActor final : public SizedActor {
    public:
        LeashKnotActor(uint64_t runtimeId, const std::string &identifier)
                : SizedActor(runtimeId, identifier, ActorSize{0.375f, 0.5f}, false) {}

        bool hasGravity() const override {
            return false;
        }

        bool isPushable() const override {
            return false;
        }

        bool isExpired() const override {
            return mExpired;
        }

        void expire() {
            mExpired = true;
        }

    private:
        bool mExpired = false;
    };
}

FALCON_REGISTER_ACTOR(LeashKnotActor, KNOT);

BalloonActor::BalloonActor(uint64_t runtimeId, const std::string &identifier) : ServerActor(runtimeId, identifier) {
    getFlags().set(ActorFlag::HasCollision, true);
}

float BalloonActor::_massOf(const MobActor &mob) {
    return number(mob.getComponent(BALLOONABLE), "mass", DEFAULT_MASS);
}

BalloonActor *BalloonActor::tiedTo(ServerNetworkHandler &owner, int64_t anchorId) {
    for (const auto &entry: owner.getActorMap()) {
        auto *balloon = dynamic_cast<BalloonActor *>(entry.second.get());
        if (balloon != nullptr && !balloon->mExpired && balloon->mAnchorId == anchorId)
            return balloon;
    }
    return nullptr;
}

bool BalloonActor::tieTo(ServerNetworkHandler &owner, MobActor &mob, const ItemStack &item) {
    if (mob.getComponent(BALLOONABLE) == nullptr || !mob.isAlive() || tiedTo(owner, mob.getUniqueId()) != nullptr)
        return false;

    Level &level = owner.getLevelFor(mob);
    const Vector3f at = mob.getPosition();
    const float soft = number(mob.getComponent(BALLOONABLE), "soft_distance", DEFAULT_SOFT_DISTANCE);
    const Vector3f above(at.x, at.y + mob.getSize().mHeight + soft, at.z);
    ServerActor *spawned = owner.spawnActor(level, IDENTIFIER, above, [&](ServerActor &actor) {
        if (auto *balloon = dynamic_cast<BalloonActor *>(&actor)) {
            balloon->mColor = (int8_t) item.mDamage;
            balloon->mAnchorId = mob.getUniqueId();
            balloon->mFallStartY = at.y;
        }
    });
    if (dynamic_cast<BalloonActor *>(spawned) == nullptr)
        return false;
    if (_massOf(mob) > 1.0f) {
        Vector3f motion = mob.getMotion();
        motion.y += HEAVY_YANK;
        mob.setMotion(motion);
    }
    owner.playNamedSound(level, "balloon.place", at, 1.0f, 1.0f);
    return true;
}

bool BalloonActor::tieToFence(ServerNetworkHandler &owner, Level &level, const Vector3i &fence, const ItemStack &item) {
    const Vector3f top((float) fence.x + 0.5f, (float) fence.y + 0.25f, (float) fence.z + 0.5f);
    ServerActor *knot = owner.spawnActor(level, KNOT, top);
    if (knot == nullptr)
        return false;
    const Vector3f above(top.x, top.y + DEFAULT_SOFT_DISTANCE, top.z);
    ServerActor *spawned = owner.spawnActor(level, IDENTIFIER, above, [&](ServerActor &actor) {
        if (auto *balloon = dynamic_cast<BalloonActor *>(&actor)) {
            balloon->mColor = (int8_t) item.mDamage;
            balloon->mAnchorId = knot->getUniqueId();
            balloon->mAnchorIsKnot = true;
        }
    });
    if (dynamic_cast<BalloonActor *>(spawned) == nullptr) {
        if (auto *leashKnot = dynamic_cast<LeashKnotActor *>(knot))
            leashKnot->expire();
        return false;
    }
    owner.playNamedSound(level, "balloon.place", top, 1.0f, 1.0f);
    return true;
}

void BalloonActor::_syncAnchor(ServerNetworkHandler &owner) {
    EntityDataMap metadata;
    EntityDataEntry anchor;
    anchor.mId = BALLOON_ANCHOR_DATA_ID;
    anchor.mFormat = EntityDataFormat::Long;
    anchor.mLongValue = mAnchorId == 0 ? -1 : mAnchorId;
    metadata.mEntries.push_back(anchor);
    owner.sendActorMetadata(*this, metadata);
}

void BalloonActor::fillSpawnMetadata(EntityDataMap &metadata) const {
    ServerActor::fillSpawnMetadata(metadata);
    EntityDataEntry color;
    color.mId = ActorFlags::COLOR_DATA_ID;
    color.mFormat = EntityDataFormat::Byte;
    color.mByteValue = mColor;
    metadata.mEntries.push_back(color);

    EntityDataEntry anchor;
    anchor.mId = BALLOON_ANCHOR_DATA_ID;
    anchor.mFormat = EntityDataFormat::Long;
    anchor.mLongValue = mAnchorId == 0 ? -1 : mAnchorId;
    metadata.mEntries.push_back(anchor);
}

void BalloonActor::_removeKnot(ServerNetworkHandler &owner) {
    if (!mAnchorIsKnot)
        return;
    if (auto *knot = dynamic_cast<LeashKnotActor *>(owner.getActor(mAnchorId)))
        knot->expire();
    mAnchorIsKnot = false;
}

void BalloonActor::release(ServerNetworkHandler &owner) {
    if (mAnchorId == 0)
        return;
    _removeKnot(owner);
    mAnchorId = 0;
    _syncAnchor(owner);
    owner.playNamedSound(owner.getLevelFor(*this), "balloon.break", getPosition(), 1.0f, 1.0f);
}

void BalloonActor::pop(ServerNetworkHandler &owner) {
    if (mExpired)
        return;
    _removeKnot(owner);
    owner.playLevelSound(owner.getLevelFor(*this), "balloonpop", getPosition());
    mExpired = true;
}

bool BalloonActor::senseDamage(ServerNetworkHandler &owner, float &, const ActorDamageSource &) {
    pop(owner);
    return false;
}

bool BalloonActor::onInteract(ServerNetworkHandler &owner, ServerPlayer &) {
    if (!mAnchorIsKnot)
        return false;
    release(owner);
    return true;
}

void BalloonActor::tick(ServerNetworkHandler &owner) {
    if (mExpired)
        return;

    Level &level = owner.getLevelFor(*this);
    Vector3f position = getPosition();
    if (!level.isChunkResident((int32_t) std::floor(position.x) >> 4, (int32_t) std::floor(position.z) >> 4))
        return;

    const float rise = riseSpeed();
    ServerActor *anchor = mAnchorId == 0 ? nullptr : owner.getActor(mAnchorId);
    auto *mob = dynamic_cast<MobActor *>(anchor);
    if (mAnchorId != 0 && (anchor == nullptr || !anchor->isAlive())) {
        release(owner);
        anchor = nullptr;
        mob = nullptr;
    }

    if (anchor == nullptr) {
        position.y += rise;
    } else {
        const Vector3f at = anchor->getPosition();
        const json::Value *balloonable = mob == nullptr ? nullptr : mob->getComponent(BALLOONABLE);
        const float soft = number(balloonable, "soft_distance", DEFAULT_SOFT_DISTANCE);
        const float maxDistance = number(balloonable, "max_distance", DEFAULT_MAX_DISTANCE);
        const float top = at.y + anchor->getSize().mHeight;
        const float dx = at.x - position.x;
        const float dz = at.z - position.z;
        if (std::sqrt(dx * dx + dz * dz + (position.y - top) * (position.y - top)) > maxDistance) {
            release(owner);
            setPosition(position);
            return;
        }

        // follows the anchor, the string taut: a light mob is carried up with it
        position.x += dx * 0.25f;
        position.z += dz * 0.25f;
        const float rest = top + soft;
        if (mob != nullptr && _massOf(*mob) <= 1.0f) {
            Vector3f motion = mob->getMotion();
            motion.y = std::max(motion.y, rise);
            mob->setMotion(motion);
            position.y = std::max(position.y, rest);
        } else {
            position.y += (rest - position.y) * 0.25f;
            if (mob != nullptr) {
                if (mob->isOnGround())
                    mFallStartY = at.y;
                else if (mFallStartY - at.y > HEAVY_FALL)
                    mExpired = true;
            }
        }
    }

    // into a block above it bursts; high in the sky it is gone, and the light mob it carried with it
    if (blockedAbove(level, position)) {
        setPosition(position);
        pop(owner);
        return;
    }
    if (position.y >= (float) level.getMaxY()) {
        if (mob != nullptr && _massOf(*mob) <= 1.0f)
            mob->despawn();
        _removeKnot(owner);
        mExpired = true;
        return;
    }

    setPosition(position);
    owner.broadcastActorMove(*this);
}

Tag BalloonActor::saveNbt() const {
    Tag data = ServerActor::saveNbt();
    if (mAnchorId != 0) {
        data.putLong(TAG_ANCHOR, mAnchorId);
        data.putByte(TAG_KNOT, mAnchorIsKnot ? 1 : 0);
    }
    data.putByte(TAG_COLOR, mColor);
    return data;
}

void BalloonActor::loadNbt(const Tag &data) {
    ServerActor::loadNbt(data);
    mAnchorId = data.getLong(TAG_ANCHOR, 0);
    mAnchorIsKnot = data.getByte(TAG_KNOT, 0) != 0;
    mColor = data.getByte(TAG_COLOR, 0);
}
