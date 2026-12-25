#include "World/Level/Block/LeverBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"

FALCON_REGISTER_BLOCK(LeverBlock, 80);

#include "World/Level/Block/BlockSupport.h"
#include "World/Level/Block/Components/PlacementOrientation.h"
#include "World/Level/Block/Systems/RedstoneSystem.h"
#include "World/Level/Level.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "Network/ServerNetworkHandler.h"
#include "Core/Event/EventBus.h"
#include "Scripting/ScriptEngine.h"

bool LeverBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:lever";
}

bool LeverBlock::canPlaceAt(Level &level, const Vector3i &position, int blockFace) const {
    const Vector3i supportPosition = BlockSupport::supportOf(position, blockFace);
    const BlockState support = level.getBlockState(supportPosition.x, supportPosition.y, supportPosition.z);
    return BlockSupport::isAttachable(support, blockFace);
}

int LeverBlock::_attachedFace(const BlockState &state) {
    const std::string direction = state.mStates.getString("lever_direction", "down_east_west");

    int facing;
    if (direction == "down_east_west" || direction == "down_north_south")
        facing = PlacementOrientation::FACE_DOWN;
    else if (direction == "up_east_west" || direction == "up_north_south")
        facing = PlacementOrientation::FACE_UP;
    else
        facing = PlacementOrientation::faceFromName(direction);

    return facing < 0 ? PlacementOrientation::FACE_DOWN : facing;
}

bool LeverBlock::canSurvive(Level &level, const Vector3i &position, const BlockState &state) const {
    return canPlaceAt(level, position, _attachedFace(state));
}

// only the block it hangs on is watched: a lever set where nothing holds it stays
bool LeverBlock::watchesNeighbour(const Vector3i &position, const BlockState &state, const Vector3i *changed) const {
    return changed != nullptr && *changed == BlockSupport::supportOf(position, _attachedFace(state));
}

// the survival check runs on a tick one later
void LeverBlock::onNeighbourChanged(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                    const BlockState &state) const {
    (void) owner;
    (void) state;
    level.scheduleUpdate(position, 1);
}

void LeverBlock::onScheduledUpdate(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                   const BlockState &state) const {
    Block::onNeighbourChanged(owner, level, position, state);
}

bool LeverBlock::isSignalSource() const {
    return true;
}

bool LeverBlock::onWindBurst(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                             const BlockState &state) const {
    RedstoneSystem::onLeverActivated(owner, level, position, state);
    return true;
}

bool LeverBlock::onInteract(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                            const BlockState &state) const {
    Level &level = owner.getLevelFor(player);
    RedstoneSystem::onLeverActivated(owner, level, position, state);
    const BlockState toggled = level.getBlockState(position.x, position.y, position.z);
    const bool powered = toggled.mStates.getBool("open_bit", false);
    owner.getScriptEngine().onLeverAction(level, position, powered, player);
    if (owner.getEventBus().after().mLeverAction.hasSubscribers()) {
        LeverActionAfterEvent event(level, position, powered, player);
        owner.getEventBus().after().mLeverAction.emit(event);
    }
    return true;
}
