#pragma once

#include "World/Level/Block/PlantBlock.h"

// fungi, roots and sprouts, on nylium, soul soil or dirt
class NetherPlantBlock : public PlantBlock {
public:
    using PlantBlock::PlantBlock;

    static bool matches(const std::string &identifier);

    // a fungus on the nylium of its colour may grow huge
    bool onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const BlockState &state,
                        ServerPlayer *player, bool rapid) const override;
};
