#pragma once

#include "World/Level/Block/PlantBlock.h"

// hangs under mangrove leaves until it is ripe, or stands on the ground as a sapling
class PropaguleBlock : public PlantBlock {
public:
    using PlantBlock::PlantBlock;

    static bool matches(const std::string &identifier);

    // a player only ever plants it
    BlockState applyPlacementOrientation(const BlockState &state, const BlockPlacementContext &context) const override;

    bool canSurvive(Level &level, const Vector3i &position, const BlockState &state) const override;
};
