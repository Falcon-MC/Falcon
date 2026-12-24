#pragma once

#include "World/Level/Block/Block.h"

#include <string>

// bone meal on coral grows the cluster and seeds pickles on the coral around it
class SeaPickleBlock final : public Block {
public:
    explicit SeaPickleBlock(const Block &block) : Block(block) {}

    static bool matches(const std::string &identifier);

    bool canPlaceAt(Level &level, const Vector3i &position, int blockFace) const override;

    PlacementMergeResult mergePlacement(Level &level, const Vector3i &clickedPosition, int blockFace,
                                        const Vector3f &clickPosition, Vector3i &position,
                                        BlockState &state) const override;

    int32_t getResourceCount(const BlockState &state) const override;

    bool canSurvive(Level &level, const Vector3i &position, const BlockState &state) const override;

    bool onFertilized(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                      const BlockState &state) const override;
};
