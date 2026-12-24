#pragma once

#include "World/Level/Block/ColumnPlantBlock.h"

#include <functional>

class ChorusPlantBlock final : public ColumnPlantBlock {
public:
    explicit ChorusPlantBlock(const Block &block) : ColumnPlantBlock(block) {}

    static bool matches(const std::string &identifier);

    bool canSurvive(Level &level, const Vector3i &position, const BlockState &state) const override;

    // half the time a fruit, whatever broke it
    bool getDrops(const BlockState &state, const ItemStack &tool, int32_t fortuneLevel,
                  std::vector<BlockDrop> &drops) const override;

    bool hasDynamicShape() const override {
        return true;
    }

    BlockState updateShape(Level &level, const Vector3i &position, const BlockState &state) const override;

    static BlockState connectedState(const BlockState &state, const std::function<const BlockState *(int)> &neighbour);
};
