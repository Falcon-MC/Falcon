#pragma once

#include "World/Level/Block/ColumnPlantBlock.h"

class NetherVinesBlock : public ColumnPlantBlock {
public:
    explicit NetherVinesBlock(const Block &block) : ColumnPlantBlock(block) {}

    static bool matches(const std::string &identifier);

    bool canSurvive(Level &level, const Vector3i &position, const BlockState &state) const override;

    bool isClimbable() const override {
        return true;
    }

    bool getDrops(const BlockState &state, const ItemStack &tool, int32_t fortuneLevel,
                  std::vector<BlockDrop> &drops) const override;
};
