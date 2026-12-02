#include "World/Level/Block/ChemicalHeatBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/IceBlock.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/Block/WaterBlock.h"
#include "World/Level/Level.h"

#include <cstdlib>

FALCON_REGISTER_BLOCK(ChemicalHeatBlock, 100);

namespace {
    // taxicab distance, as far as a torch's light melts
    const int32_t MELT_REACH = 2;
}

bool ChemicalHeatBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:chemical_heat";
}

void ChemicalHeatBlock::onPlacedInLevel(ServerNetworkHandler &, Level &level, const Vector3i &position,
                                        const BlockState &) const {
    level.scheduleUpdate(position, 1);
}

void ChemicalHeatBlock::onScheduledUpdate(ServerNetworkHandler &, Level &level, const Vector3i &position,
                                          const BlockState &) const {
    _melt(level, position);
}

void ChemicalHeatBlock::onRandomTick(ServerNetworkHandler &, Level &level, const Vector3i &position,
                                     const BlockState &) const {
    _melt(level, position);
}

void ChemicalHeatBlock::_melt(Level &level, const Vector3i &position) {
    for (int32_t x = -MELT_REACH; x <= MELT_REACH; ++x) {
        for (int32_t y = -MELT_REACH; y <= MELT_REACH; ++y) {
            for (int32_t z = -MELT_REACH; z <= MELT_REACH; ++z) {
                if (std::abs(x) + std::abs(y) + std::abs(z) > MELT_REACH)
                    continue;
                const Vector3i at(position.x + x, position.y + y, position.z + z);
                const std::string &name = level.getBlockState(at.x, at.y, at.z).mName;
                if (name == IceBlock::IDENTIFIER)
                    BlockChangeSystem::change(level, at,
                                              level.getDimensionType() == DimensionType::Nether
                                                      ? BlockState(BlockNames::AIR)
                                                      : WaterBlock::source(),
                                              BlockChangeCause::Fade, true);
                else if (name == BlockNames::SNOW_LAYER)
                    BlockChangeSystem::change(level, at, BlockState(BlockNames::AIR), BlockChangeCause::Fade, true);
            }
        }
    }
}
