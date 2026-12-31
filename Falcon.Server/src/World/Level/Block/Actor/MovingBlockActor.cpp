#include "World/Level/Block/Actor/MovingBlockActor.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/Systems/PistonSystem.h"
#include "World/Level/Level.h"

#include <memory>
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
    if (mCarriedActor.has_value())
        data.put(TAG_ACTOR, *mCarriedActor);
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
    if (const Tag *actor = data.get(TAG_ACTOR); actor != nullptr && actor->getType() == Tag::Type::Compound)
        mCarriedActor = *actor;
}

Tag MovingBlockActor::getSpawnCompound() const {
    Tag data = saveNbt();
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

    const BlockState carried = mCarried;
    std::optional<Tag> carriedActor = std::move(mCarriedActor);
    // kept to the end of the tick: it takes its own place in the store
    const std::unique_ptr<BlockActor> self = level.getBlockActors().take(position);
    level.setBlock(position, carried, true);
    if (carriedActor.has_value()) {
        carriedActor->putInt("x", position.x);
        carriedActor->putInt("y", position.y);
        carriedActor->putInt("z", position.z);
        level.getBlockActors().addLoaded({*carriedActor}, owner.getCodecContext());
    }
    return true;
}

void MovingBlockActor::carry(const BlockState &block, const Vector3i &piston, bool expanding) {
    mCarried = block;
    mPiston = piston;
    mExpanding = expanding;
}
