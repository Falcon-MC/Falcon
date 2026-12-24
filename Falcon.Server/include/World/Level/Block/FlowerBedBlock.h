#pragma once

#include "World/Level/Block/PlantBlock.h"

// petals, wildflowers and leaf litter, one to four in a block
class FlowerBedBlock : public PlantBlock {
public:
    using PlantBlock::PlantBlock;

    static bool matches(const std::string &identifier);

    PlacementMergeResult mergePlacement(Level &level, const Vector3i &clickedPosition, int blockFace,
                                        const Vector3f &clickPosition, Vector3i &position,
                                        BlockState &state) const override;

    int32_t getResourceCount(const BlockState &state) const override;

    // one more in the block, or an item once it holds four; leaf litter takes nothing
    bool onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const BlockState &state,
                        ServerPlayer *player, bool rapid) const override;
};
