#pragma once

#include "World/Level/Block/ColumnPlantBlock.h"

class NetherVinesBlock : public ColumnPlantBlock {
public:
    explicit NetherVinesBlock(const Block &block) : ColumnPlantBlock(block) {}

    static bool matches(const std::string &identifier);

    bool canSurvive(Level &level, const Vector3i &position, const BlockState &state) const override;

    bool trimTip(Level &level, const Vector3i &position, const BlockState &state) const override;

    // several blocks at the free end, each one less likely than the last
    bool onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const BlockState &state,
                        ServerPlayer *player, bool rapid) const override;

    void onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                      const BlockState &state) const override;

    bool hasRandomTick() const override {
        return true;
    }

    bool isClimbable() const override {
        return true;
    }

    bool getDrops(const BlockState &state, const ItemStack &tool, int32_t fortuneLevel,
                  std::vector<BlockDrop> &drops) const override;
};
