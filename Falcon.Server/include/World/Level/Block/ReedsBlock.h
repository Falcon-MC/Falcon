#pragma once

#include "World/Level/Block/PlantBlock.h"

class ReedsBlock : public PlantBlock {
public:
    using PlantBlock::PlantBlock;

    static bool matches(const std::string &identifier);

    bool canPlaceAt(Level &level, const Vector3i &position, int face) const override;

    bool canSurvive(Level &level, const Vector3i &position, const BlockState &state) const override;

    // up to its full height at once
    bool onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const BlockState &state,
                        ServerPlayer *player, bool rapid) const override;

    void onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                      const BlockState &state) const override;

    bool hasRandomTick() const override {
        return true;
    }
};
