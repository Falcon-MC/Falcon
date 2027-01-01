#pragma once

#include "World/Level/Block/Block.h"

#include <string>

class GrassPathBlock : public Block {
public:
    explicit GrassPathBlock(const Block &block) : Block(block) {}

    static bool matches(const std::string &identifier);

    // turns to dirt under anything of a solid material, fence gates aside
    void onNeighbourChanged(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                            const BlockState &state) const override;

    bool getCollisionShape(const BlockState &state, const Actor *actor, AxisAlignedBB &shape) const override;
};
