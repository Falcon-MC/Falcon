#include "World/Level/Block/DaylightDetectorBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"

FALCON_REGISTER_BLOCK(DaylightDetectorBlock, 70);

#include "Core/Math/MathConstants.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Actor/DaylightDetectorBlockActor.h"
#include "World/Level/Level.h"
#include "World/Level/LightSystem.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "Network/ServerNetworkHandler.h"

#include <algorithm>
#include <cmath>

namespace {
    const char *DAYLIGHT_DETECTOR = "minecraft:daylight_detector";
    const char *DAYLIGHT_DETECTOR_INVERTED = "minecraft:daylight_detector_inverted";
    const char *SIGNAL = "redstone_signal";
}

DaylightDetectorBlock::DaylightDetectorBlock(const Block &base) : Block(base) {}

bool DaylightDetectorBlock::matches(const std::string &identifier) {
    return identifier == DAYLIGHT_DETECTOR || identifier == DAYLIGHT_DETECTOR_INVERTED;
}

bool DaylightDetectorBlock::isSignalSource() const {
    return true;
}

const char *DaylightDetectorBlock::getBlockActorId() const {
    return DaylightDetectorBlockActor::BLOCK_ACTOR_ID;
}

void DaylightDetectorBlock::onPlacedInLevel(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                            const BlockState &state) const {
    (void) owner;
    (void) state;
    level.getBlockActors().getOrCreate<DaylightDetectorBlockActor>(position);
}

int DaylightDetectorBlock::computeSignal(Level &level, const Vector3i &position, bool inverted) {
    const int light = level.getSkyLightAt(position.x, position.y, position.z) - level.getSkyLightSubtracted();
    if (inverted)
        return std::clamp(LightSystem::MAX_LIGHT - light, 0, (int) LightSystem::MAX_LIGHT);
    if (light <= 0)
        return 0;

    float angle = LightSystem::calculateCelestialAngle(level.getTime()) * MathConstants::TWO_PI_F;
    const float noon = angle < MathConstants::PI_F ? 0.0f : MathConstants::TWO_PI_F;
    angle += (noon - angle) * 0.2f;
    return std::clamp((int) std::lround((float) light * std::cos(angle)), 0, (int) LightSystem::MAX_LIGHT);
}

void DaylightDetectorBlock::readLight(Level &level, const Vector3i &position, const BlockState &state) {
    const int signal = computeSignal(level, position, state.mName == DAYLIGHT_DETECTOR_INVERTED);
    if (state.mStates.getInt(SIGNAL, 0) == signal)
        return;
    Tag states = state.mStates;
    states.putInt(SIGNAL, signal);
    level.setBlock(position, BlockState(state.mName, states), false);
}

bool DaylightDetectorBlock::onInteract(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                                       const BlockState &state) const {
    BlockState toggled = state;
    toggled.mName = state.mName == DAYLIGHT_DETECTOR ? DAYLIGHT_DETECTOR_INVERTED : DAYLIGHT_DETECTOR;

    owner.getLevelFor(player).setBlockState(position.x, position.y, position.z, toggled);
    return true;
}
