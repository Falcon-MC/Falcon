#pragma once

#include "World/Level/Block/ColumnPlantBlock.h"

#include <string>

// hanging roots and hanging moss: drops itself only, with shears or Silk Touch
class ShearableVegetationBlock : public ColumnPlantBlock {
public:
    explicit ShearableVegetationBlock(const Block &block) : ColumnPlantBlock(block) {}

    static bool matches(const std::string &identifier);

    bool canSurvive(Level &level, const Vector3i &position, const BlockState &state) const override;

    // the moss gets longer by one block
    bool onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const BlockState &state,
                        ServerPlayer *player, bool rapid) const override;

    bool getDrops(const BlockState &state, const ItemStack &tool, int32_t fortuneLevel,
                  std::vector<BlockDrop> &drops) const override;
};
