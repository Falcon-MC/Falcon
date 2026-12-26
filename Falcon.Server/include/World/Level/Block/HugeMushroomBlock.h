#pragma once

#include "World/Level/Block/Block.h"

// a cap or a stem of a huge mushroom; its bits say which faces are covered
class HugeMushroomBlock final : public Block {
public:
    explicit HugeMushroomBlock(const Block &block) : Block(block) {}

    static bool matches(const std::string &identifier);

    BlockState getItemState() const override;

    bool getDrops(const BlockState &state, const ItemStack &tool, int32_t fortuneLevel,
                  std::vector<BlockDrop> &drops) const override;
};
