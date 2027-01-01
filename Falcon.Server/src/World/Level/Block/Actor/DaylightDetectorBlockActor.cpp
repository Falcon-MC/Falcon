#include "World/Level/Block/Actor/DaylightDetectorBlockActor.h"

#include "World/Level/Block/DaylightDetectorBlock.h"
#include "World/Level/Level.h"

namespace {
    constexpr int64_t READ_INTERVAL = 20;
}

Tag DaylightDetectorBlockActor::saveNbt() const {
    return Tag::ofCompound();
}

void DaylightDetectorBlockActor::loadNbt(const Tag &data, const PacketCodecContext &context) {
    (void) data;
    (void) context;
}

bool DaylightDetectorBlockActor::tick(ServerNetworkHandler &owner) {
    (void) owner;
    Level *level = getLevel();
    if (level == nullptr)
        return true;
    const Vector3i &position = getPosition();
    const BlockState *state = level->peekBlockPtr(position.x, position.y, position.z);
    if (state == nullptr)
        return true;
    if (!DaylightDetectorBlock::matches(state->mName))
        return false;
    if (level->getTime() % READ_INTERVAL == 0)
        DaylightDetectorBlock::readLight(*level, position, *state);
    return true;
}
