#pragma once

#include "World/Level/Block/ReplaceableBlock.h"

// one block of it, or two that hold each other
class SeagrassBlock : public ReplaceableBlock {
public:
    explicit SeagrassBlock(const Block &block) : ReplaceableBlock(block) {}

    static bool matches(const std::string &identifier);

    bool canSurvive(Level &level, const Vector3i &position, const BlockState &state) const override;

    // the short one gets tall when there is water above it
    bool onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const BlockState &state,
                        ServerPlayer *player, bool rapid) const override;
};
