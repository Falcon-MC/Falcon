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

    // ripens where it hangs; on the ground one tick in 7 makes it a mangrove
    void onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                      const BlockState &state) const override;

    bool hasRandomTick() const override {
        return true;
    }

    bool onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const BlockState &state,
                        ServerPlayer *player, bool rapid) const override;
};
