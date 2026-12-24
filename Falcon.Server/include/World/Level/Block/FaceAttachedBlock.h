#pragma once

#include "World/Level/Block/Block.h"

#include <string>

class FaceAttachedBlock : public Block {
public:
    explicit FaceAttachedBlock(const Block &block) : Block(block) {}

    static bool matches(const std::string &identifier);

    BlockState applyPlacementOrientation(const BlockState &state, const BlockPlacementContext &context) const override;

    // amethyst goes with the block it grew on; a skull needs none
    bool canSurvive(Level &level, const Vector3i &position, const BlockState &state) const override;
};
