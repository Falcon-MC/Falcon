#pragma once

#include "World/Level/Block/PlantBlock.h"

// the small flowers bone meal multiplies on the grass around
class FlowerBlock : public PlantBlock {
public:
    using PlantBlock::PlantBlock;

    static bool matches(const std::string &identifier);

    bool onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const BlockState &state,
                        ServerPlayer *player, bool rapid) const override;
};
