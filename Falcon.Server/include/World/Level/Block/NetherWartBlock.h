#pragma once

#include "World/Level/Block/CropBlock.h"

class NetherWartBlock : public CropBlock {
public:
    using CropBlock::CropBlock;

    static bool matches(const std::string &identifier);

    bool getDrops(const BlockState &state, const ItemStack &tool, int32_t fortune,
                  std::vector<BlockDrop> &drops) const override;

    void onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                      const BlockState &state) const override;

    // ordinary ticks are its only growth path
    bool growBy(Level &, const Vector3i &, const BlockState &, int, ServerPlayer *) const override {
        return false;
    }
};
