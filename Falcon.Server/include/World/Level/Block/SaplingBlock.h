#pragma once

#include "World/Level/Block/PlantBlock.h"

class SaplingBlock : public PlantBlock {
public:
    using PlantBlock::PlantBlock;

    static bool matches(const std::string &identifier);

    void onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                      const BlockState &state) const override;

    bool hasRandomTick() const override {
        return true;
    }

    // `instantly`: the tree grows at once, as Education Edition's super fertilizer makes it
    bool fertilize(Level &level, const Vector3i &position, const BlockState &state, ServerPlayer *player,
                   bool instantly = false) const;

private:
    void advanceGrowth(Level &level, const Vector3i &position, const BlockState &state, ServerPlayer *player,
                       bool forceTree) const;
};
