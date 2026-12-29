#include "World/Level/Block/Actor/ChestBlockActor.h"

#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/BlockEventPacket.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Systems/RedstoneSystem.h"
#include "World/Level/Level.h"

namespace {
    const char *TAG_PAIR_X = "pairx";
    const char *TAG_PAIR_Z = "pairz";
    const char *TAG_PAIR_LEAD = "pairlead";
    const char *TAG_FORCE_UNPAIR = "forceunpair";

    const int32_t LID_EVENT_TYPE = 1;

    bool isHorizontalNeighbour(int64_t dx, int64_t dz) {
        return (dx == 0 && (dz == -1 || dz == 1)) || (dz == 0 && (dx == -1 || dx == 1));
    }

    bool isPrimaryOf(const Vector3i &first, const Vector3i &second) {
        return (first.x + (second.z << 15)) <= (second.x + (first.z << 15));
    }
}

Tag ChestBlockActor::saveNbt() const {
    Tag data = mInventory.saveNbt();

    if (mPaired) {
        data.putInt(TAG_PAIR_X, mPairPosition.x);
        data.putInt(TAG_PAIR_Z, mPairPosition.z);
        data.putByte(TAG_PAIR_LEAD, mPairLead ? 1 : 0);
    } else if (mForceUnpair) {
        data.putByte(TAG_FORCE_UNPAIR, 1);
    }

    return data;
}

Tag ChestBlockActor::getSpawnCompound() const {
    Tag data = BlockActor::getSpawnCompound();
    if (mPaired) {
        data.putInt(TAG_PAIR_X, mPairPosition.x);
        data.putInt(TAG_PAIR_Z, mPairPosition.z);
    } else if (mForceUnpair) {
        data.putByte(TAG_FORCE_UNPAIR, 1);
    }
    return data;
}

void ChestBlockActor::loadNbt(const Tag &data, const PacketCodecContext &context) {
    mPaired = data.contains(TAG_PAIR_X, Tag::Type::Int) && data.contains(TAG_PAIR_Z, Tag::Type::Int);
    mForceUnpair = !mPaired && data.getByte(TAG_FORCE_UNPAIR) != 0;
    if (mPaired) {
        mPairPosition = Vector3i(data.getInt(TAG_PAIR_X), mPosition.y, data.getInt(TAG_PAIR_Z));
        mPairLead = data.getByte(TAG_PAIR_LEAD) != 0;
    }

    mInventory.loadNbt(data, context);
}

std::optional<Vector3i> ChestBlockActor::savedPairOffset(const Tag &data, const Vector3i &origin,
                                                        const Vector3i &local) {
    const Tag *pairX = data.get(TAG_PAIR_X);
    const Tag *pairZ = data.get(TAG_PAIR_Z);
    if (pairX == nullptr || pairZ == nullptr || pairX->getType() != Tag::Type::Int || pairZ->getType() != Tag::Type::Int)
        return std::nullopt;

    const Tag *x = data.get("x");
    const Tag *z = data.get("z");
    const int64_t sourceX = x != nullptr && x->getType() == Tag::Type::Int ? x->asInt() : (int64_t) origin.x + local.x;
    const int64_t sourceZ = z != nullptr && z->getType() == Tag::Type::Int ? z->asInt() : (int64_t) origin.z + local.z;
    const int64_t dx = pairX->asInt() - sourceX;
    const int64_t dz = pairZ->asInt() - sourceZ;
    if (isHorizontalNeighbour(dx, dz))
        return Vector3i((int32_t) dx, 0, (int32_t) dz);
    return std::nullopt;
}

void ChestBlockActor::setSavedPair(Tag &data, const std::optional<Vector3i> &position) {
    if (position.has_value()) {
        data.putInt(TAG_PAIR_X, position->x);
        data.putInt(TAG_PAIR_Z, position->z);
        data.remove(TAG_FORCE_UNPAIR);
    } else if (data.contains(TAG_PAIR_X) || data.contains(TAG_PAIR_Z)) {
        data.remove(TAG_PAIR_X);
        data.remove(TAG_PAIR_Z);
        data.remove(TAG_PAIR_LEAD);
        data.putByte(TAG_FORCE_UNPAIR, 1);
    }
}

void ChestBlockActor::pairWith(ChestBlockActor &other) {
    mPaired = true;
    mPairPosition = other.getPosition();
    other.mPaired = true;
    other.mPairPosition = mPosition;

    const bool selfPrimary = isPrimaryOf(mPosition, other.mPosition);
    mPairLead = selfPrimary;
    other.mPairLead = !selfPrimary;
    mForceUnpair = false;
    other.mForceUnpair = false;
}

void ChestBlockActor::unpair() {
    if (!mPaired)
        return;

    ChestBlockActor *pair = getPair();
    mPaired = false;
    mPairLead = false;
    mForceUnpair = true;

    if (pair != nullptr) {
        pair->mPaired = false;
        pair->mPairLead = false;
        pair->mForceUnpair = true;
    }
}

void ChestBlockActor::forceClose() {
    if (!mPaired)
        return;

    ChestBlockActor *pair = getPair();
    const bool wasOpen = mViewers > 0 || (pair != nullptr && pair->mViewers > 0);
    mViewers = 0;
    unpair();
    if (pair == nullptr)
        return;

    pair->mViewers = 0;
    ServerNetworkHandler *owner = mLevel == nullptr ? nullptr : mLevel->getOwner();
    if (owner == nullptr)
        return;

    BlockActionHandler::broadcastBlockActorData(*owner, *mLevel, *pair);
    if (!wasOpen)
        return;

    pair->animateLid(*owner, false);
    RedstoneSystem::queueRedstoneNotification(*mLevel, pair->getPosition());
}

void ChestBlockActor::onRemoved() {
    forceClose();
}

// the game closes a chest a piston lifts, the rest of its double chest with it, and the pair splits
void ChestBlockActor::onPistonMove() {
    forceClose();
}

void ChestBlockActor::animateLid(ServerNetworkHandler &owner, bool open) {
    if (mLevel == nullptr)
        return;

    const Vector3f center((float) mPosition.x + 0.5f, (float) mPosition.y + 0.5f, (float) mPosition.z + 0.5f);
    BlockEventPacket event;
    event.mBlockPosition = mPosition;
    event.mEventType = LID_EVENT_TYPE;
    event.mEventData = open ? 1 : 0;
    BlockActionHandler::broadcastToViewers(owner, *mLevel, center, event);

    owner.playLevelSound(*mLevel, open ? LevelSoundEvent::CHEST_OPEN : LevelSoundEvent::CHEST_CLOSED, center);

    ChestBlockActor *pair = getPair();
    if (pair == nullptr)
        return;

    const Vector3i &pairPosition = pair->getPosition();
    BlockEventPacket pairEvent;
    pairEvent.mBlockPosition = pairPosition;
    pairEvent.mEventType = LID_EVENT_TYPE;
    pairEvent.mEventData = open ? 1 : 0;
    BlockActionHandler::broadcastToViewers(
            owner, *mLevel,
            Vector3f((float) pairPosition.x + 0.5f, (float) pairPosition.y + 0.5f, (float) pairPosition.z + 0.5f),
            pairEvent);
}

// another chest may stand where a removed half was: only one paired back is the partner
ChestBlockActor *ChestBlockActor::getPair() const {
    if (!mPaired || mLevel == nullptr || mPairPosition.y != mPosition.y
        || !isHorizontalNeighbour((int64_t) mPairPosition.x - mPosition.x, (int64_t) mPairPosition.z - mPosition.z))
        return nullptr;

    ChestBlockActor *pair = mLevel->getBlockActors().find<ChestBlockActor>(mPairPosition);
    return pair != nullptr && pair->mPaired && pair->mPairPosition == mPosition ? pair : nullptr;
}

void ChestBlockActor::addViewer() {
    ++mViewers;
}

void ChestBlockActor::removeViewer() {
    if (mViewers > 0)
        --mViewers;
}

int ChestBlockActor::getViewerCount() const {
    const ChestBlockActor *pair = getPair();
    return pair == nullptr ? mViewers : mViewers + pair->mViewers;
}

Container *ChestBlockActor::getContainer() {
    ChestBlockActor *pair = getPair();
    if (pair == nullptr) {
        mDoubleInventory.reset();
        return &mInventory;
    }

    ChestBlockActor *primary = getPrimary();
    ChestBlockActor *secondary = primary == this ? pair : this;

    // kept while the pair holds: a caller may still use the pointer an earlier call returned
    if (mDoubleInventory == nullptr || !mDoubleInventory->wraps(primary->mInventory, secondary->mInventory))
        mDoubleInventory.reset(new DoubleChestInventory(primary->mInventory, secondary->mInventory));
    return mDoubleInventory.get();
}

ChestBlockActor *ChestBlockActor::getPrimary() {
    if (!mPaired)
        return this;

    ChestBlockActor *pair = getPair();
    if (pair == nullptr)
        return this;

    return mPairLead ? this : pair;
}
