#pragma once

#include "World/Level/Block/Block.h"

#include <string>

class TorchBlock : public Block {
public:
    explicit TorchBlock(const Block &block) : Block(block) {}

    static bool matches(const std::string &identifier);

    BlockState applyPlacementOrientation(const BlockState &state, const BlockPlacementContext &context) const override;

    // a torch a command or a script puts with no side takes the first one that holds it; soul and redstone torches
    // stay as they are
    void onPlacedInLevel(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                         const BlockState &state) const override;

    bool canPlaceAt(Level &level, const Vector3i &position, int blockFace) const override;

    bool canSurvive(Level &level, const Vector3i &position, const BlockState &state) const override;
};
