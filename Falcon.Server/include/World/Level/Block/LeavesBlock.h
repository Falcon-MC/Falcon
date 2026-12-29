#pragma once

#include "World/Level/Block/Block.h"

class LeavesBlock : public Block {
public:
    explicit LeavesBlock(const Block &block) : Block(block) {}

    static bool matches(const std::string &identifier);

    bool isLeaves() const override {
        return true;
    }

    BlockState applyPlacementOrientation(const BlockState &state, const BlockPlacementContext &context) const override;

    void onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                      const BlockState &state) const override;

    bool hasRandomTick() const override {
        return true;
    }

    void onNeighbourChanged(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                            const BlockState &state) const override;

    bool getDrops(const BlockState &state, const ItemStack &tool, int32_t fortuneLevel,
                  std::vector<BlockDrop> &drops) const override;
};
