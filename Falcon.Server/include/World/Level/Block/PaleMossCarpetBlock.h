#pragma once

#include "World/Level/Block/Block.h"

#include <string>

class PaleMossCarpetBlock final : public Block {
public:
    explicit PaleMossCarpetBlock(const Block &block) : Block(block) {}

    static bool matches(const std::string &identifier);

    bool canPlaceAt(Level &level, const Vector3i &position, int blockFace) const override;

    bool canSurvive(Level &level, const Vector3i &position, const BlockState &state) const override;

    // a block that changes beside it makes it climb the full blocks around, higher where its upper part does
    void onNeighbourChanged(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                            const BlockState &state) const override;

    uint8_t getVibrationProperties() const override;
};
