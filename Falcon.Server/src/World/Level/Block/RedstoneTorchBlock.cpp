#include "World/Level/Block/RedstoneTorchBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/Circuit/CircuitSystem.h"
#include "World/Level/Block/Systems/RedstoneSystem.h"
#include "World/Level/Level.h"

FALCON_REGISTER_BLOCK(RedstoneTorchBlock, 165);

namespace {
    const char *REDSTONE_TORCH = "minecraft:redstone_torch";
    const char *UNLIT_REDSTONE_TORCH = "minecraft:unlit_redstone_torch";
}

bool RedstoneTorchBlock::matches(const std::string &identifier) {
    return identifier == REDSTONE_TORCH || identifier == UNLIT_REDSTONE_TORCH;
}

bool RedstoneTorchBlock::isSignalSource() const {
    return isLit();
}

bool RedstoneTorchBlock::isLit() const {
    return getIdentifier() == REDSTONE_TORCH;
}

void RedstoneTorchBlock::onNeighbourChanged(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                            const BlockState &state) const {
    BaseCircuitComponent *component = RedstoneSystem::circuitOf(level).findComponent(position);
    if (component != nullptr && component->getInstanceType() == CircuitComponentType::Torch)
        static_cast<RedstoneTorchCapacitor *>(component)->resetBurnOut();
    TorchBlock::onNeighbourChanged(owner, level, position, state);
}

BlockState RedstoneTorchBlock::getLitState(const BlockState &state) {
    return BlockState(REDSTONE_TORCH, state.mStates);
}

BlockState RedstoneTorchBlock::getUnlitState(const BlockState &state) {
    return BlockState(UNLIT_REDSTONE_TORCH, state.mStates);
}
