#pragma once

#include "World/Level/Block/Block.h"

// a plant whose blocks hold one another. The game looks at the support of a block on the tick after its neighbour
// changed: a cut plant comes down block after block
class ColumnPlantBlock : public Block {
public:
    explicit ColumnPlantBlock(const Block &block) : Block(block) {}

    void onNeighbourChanged(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                            const BlockState &state) const override;

    void onScheduledUpdate(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                           const BlockState &state) const override;

    virtual bool trimTip(Level &, const Vector3i &, const BlockState &) const {
        return false;
    }

protected:
    static bool trimToAge(Level &level, const Vector3i &position, const BlockState &state, const char *ageState,
                          int32_t maxAge);

    // whether a block that lost its support leaves its drops
    virtual bool dropsWithoutSupport() const {
        return true;
    }
};
