#include "World/Level/Block/Actor/MovingBlockActor.h"

#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Actor/PistonArmBlockActor.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/Systems/PistonSystem.h"
#include "World/Level/Level.h"

#include <utility>

namespace {
    const char *const TAG_BLOCK = "movingBlock";
    const char *const TAG_EXTRA = "movingBlockExtra";
    const char *const TAG_ACTOR = "movingEntity";
    const char *const TAG_EXPANDING = "expanding";
    const char *const TAG_PISTON_X = "pistonPosX";
    const char *const TAG_PISTON_Y = "pistonPosY";
    const char *const TAG_PISTON_Z = "pistonPosZ";
}

Tag MovingBlockActor::saveNbt() const {
    Tag data = Tag::ofCompound();
    data.put(TAG_BLOCK, mCarried.toNbt());
    data.put(TAG_EXTRA, BlockState(BlockNames::AIR).toNbt());
    data.putInt(TAG_PISTON_X, mPiston.x);
    data.putInt(TAG_PISTON_Y, mPiston.y);
    data.putInt(TAG_PISTON_Z, mPiston.z);
    data.putByte(TAG_EXPANDING, mExpanding ? 1 : 0);
    if (mCarriedActor != nullptr)
        data.put(TAG_ACTOR, mCarriedActor->saveWithPosition());
    else if (mSavedActor.has_value())
        data.put(TAG_ACTOR, *mSavedActor);
    return data;
}

void MovingBlockActor::loadNbt(const Tag &data, const PacketCodecContext &context) {
    (void) context;

    mCarried = BlockState(BlockNames::AIR);
    if (const Tag *block = data.get(TAG_BLOCK); block != nullptr && block->getType() == Tag::Type::Compound) {
        const Tag *states = block->get("states");
        const std::string name = block->getString("name");
        if (!name.empty())
            mCarried = states == nullptr ? BlockState(name) : BlockState(name, *states);
    }
    mPiston = Vector3i(data.getInt(TAG_PISTON_X), data.getInt(TAG_PISTON_Y), data.getInt(TAG_PISTON_Z));
    mExpanding = data.getByte(TAG_EXPANDING) != 0;
    mCarriedActor.reset();
    mSavedActor.reset();
    if (const Tag *actor = data.get(TAG_ACTOR); actor != nullptr && actor->getType() == Tag::Type::Compound)
        mSavedActor = *actor;
}

Tag MovingBlockActor::getSpawnCompound() const {
    Tag data = saveNbt();
    // what a chest carries is no business of the clients
    data.remove(TAG_ACTOR);
    data.putString("id", BLOCK_ACTOR_ID);
    data.putInt("x", mPosition.x);
    data.putInt("y", mPosition.y);
    data.putInt("z", mPosition.z);
    return data;
}

bool MovingBlockActor::tick(ServerNetworkHandler &owner) {
    Level &level = *mLevel;
    const Vector3i position = mPosition;
    if (PistonSystem::isMovingInto(level, position))
        return true;
    // a piston loaded in the middle of its move takes it up on its own tick
    const auto *piston = level.getBlockActors().find<PistonArmBlockActor>(mPiston);
    if (piston != nullptr && piston->isMoving())
        return true;

    // the actor is gone after this
    if (land(owner, level, position))
        level.updateAround(position);
    return true;
}

void MovingBlockActor::carry(const BlockState &block, std::unique_ptr<BlockActor> actor, const Vector3i &piston,
                             bool expanding) {
    mCarried = block;
    mCarriedActor = std::move(actor);
    mPiston = piston;
    mExpanding = expanding;
}

bool MovingBlockActor::land(ServerNetworkHandler &owner, Level &level, const Vector3i &position) {
    BlockActorStore &store = level.getBlockActors();
    if (store.find<MovingBlockActor>(position) == nullptr)
        return false;

    // out of the store for good, and kept to the end: its own tick can be what lands it
    const std::unique_ptr<BlockActor> taken = store.take(position);
    MovingBlockActor &moving = static_cast<MovingBlockActor &>(*taken);
    if (level.getBlockState(position.x, position.y, position.z).mName != BlockNames::MOVING_BLOCK)
        return false;

    level.setBlock(position, moving.mCarried, false);
    if (moving.mCarriedActor != nullptr) {
        moving.mCarriedActor->setPosition(position);
        store.insert(std::move(moving.mCarriedActor));
    } else if (moving.mSavedActor.has_value()) {
        moving.mSavedActor->putInt("x", position.x);
        moving.mSavedActor->putInt("y", position.y);
        moving.mSavedActor->putInt("z", position.z);
        store.addLoaded({*moving.mSavedActor}, owner.getCodecContext());
    }
    if (const BlockActor *landed = store.find(position))
        BlockActionHandler::broadcastBlockActorData(owner, level, *landed);
    return true;
}
