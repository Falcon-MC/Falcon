#pragma once

#include "World/Level/Block/PlantBlock.h"

class DryGrassBlock : public PlantBlock {
public:
    using PlantBlock::PlantBlock;

    static bool matches(const std::string &identifier);

    // the short one gets tall, the tall one seeds a short one beside it
    bool onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const BlockState &state,
                        ServerPlayer *player, bool rapid) const override;
};
