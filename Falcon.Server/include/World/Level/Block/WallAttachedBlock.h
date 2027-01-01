#pragma once

#include "World/Level/Block/Block.h"

#include <string>

class WallAttachedBlock : public Block {
public:
    explicit WallAttachedBlock(const Block &block) : Block(block) {}

    static bool matches(const std::string &identifier);

    // a coral fan put against the side of a block becomes its wall block
    BlockState applyPlacementOrientation(const BlockState &state, const BlockPlacementContext &context) const override;

    bool canSurvive(Level &level, const Vector3i &position, const BlockState &state) const override;

    std::string getResourceItem(const BlockState &state) const override;

    // a coral fan only drops with Silk Touch
    bool getDrops(const BlockState &state, const ItemStack &tool, int32_t fortuneLevel,
                  std::vector<BlockDrop> &drops) const override;
};
