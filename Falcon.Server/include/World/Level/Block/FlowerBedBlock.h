#pragma once

#include "World/Level/Block/PlantBlock.h"

// petals, wildflowers and leaf litter, one to four in a block
class FlowerBedBlock : public PlantBlock {
public:
    using PlantBlock::PlantBlock;

    static bool matches(const std::string &identifier);

    // one more in the block, or an item once it holds four; leaf litter takes nothing
    bool onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const BlockState &state,
                        ServerPlayer *player, bool rapid) const override;
};
