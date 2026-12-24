#pragma once

#include "World/Level/Block/PlantBlock.h"

// short grass and ferns, which bone meal makes two blocks tall
class ShortGrassBlock : public PlantBlock {
public:
    using PlantBlock::PlantBlock;

    static bool matches(const std::string &identifier);

    bool onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const BlockState &state,
                        ServerPlayer *player, bool rapid) const override;
};
