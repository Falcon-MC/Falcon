#include "World/Level/Block/ButtonBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"

FALCON_REGISTER_BLOCK(ButtonBlock, 90);

#include "World/Level/Block/BlockSupport.h"
#include "World/Level/Block/Components/PlacementOrientation.h"
#include "World/Level/Block/Systems/RedstoneSystem.h"
#include "World/Level/Level.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "Network/ServerNetworkHandler.h"
#include "Core/Event/EventBus.h"
#include "Scripting/ScriptEngine.h"

namespace {
    const char *BUTTON_SUFFIX = "_button";
    const size_t BUTTON_SUFFIX_LENGTH = 7;
}

bool ButtonBlock::canPlaceAt(Level &level, const Vector3i &position, int blockFace) const {
    const Vector3i supportPosition = BlockSupport::supportOf(position, blockFace);
    const BlockState support = level.getBlockState(supportPosition.x, supportPosition.y, supportPosition.z);
    return BlockSupport::isAttachable(support, blockFace);
}

bool ButtonBlock::canSurvive(Level &level, const Vector3i &position, const BlockState &state) const {
    const int facing = std::clamp(state.mStates.getInt("facing_direction", PlacementOrientation::FACE_UP), 0, 5);
    return canPlaceAt(level, position, facing);
}

bool ButtonBlock::matches(const std::string &identifier) {
    if (identifier.size() < BUTTON_SUFFIX_LENGTH)
        return false;

    return identifier.compare(identifier.size() - BUTTON_SUFFIX_LENGTH, BUTTON_SUFFIX_LENGTH, BUTTON_SUFFIX) == 0;
}

bool ButtonBlock::isSignalSource() const {
    return true;
}

bool ButtonBlock::onWindBurst(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                              const BlockState &state) const {
    if (state.mStates.getBool("button_pressed_bit", false))
        return false;
    RedstoneSystem::onButtonActivated(owner, level, position, state);
    owner.getScriptEngine().onButtonPush(level, position, nullptr);
    if (owner.getEventBus().after().mButtonPush.hasSubscribers()) {
        ButtonPushAfterEvent event(level, position, nullptr);
        owner.getEventBus().after().mButtonPush.emit(event);
    }
    return true;
}

bool ButtonBlock::onInteract(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                             const BlockState &state) const {
    Level &level = owner.getLevelFor(player);
    const bool wasPressed = state.mStates.getBool("button_pressed_bit", false);
    RedstoneSystem::onButtonActivated(owner, level, position, state, &player);
    if (wasPressed)
        return true;
    owner.getScriptEngine().onButtonPush(level, position, &player);
    if (owner.getEventBus().after().mButtonPush.hasSubscribers()) {
        ButtonPushAfterEvent event(level, position, &player);
        owner.getEventBus().after().mButtonPush.emit(event);
    }
    return true;
}
