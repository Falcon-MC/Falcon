#pragma once

#include "World/Level/Block/PlantBlock.h"

class DoublePlantBlock : public PlantBlock {
public:
    explicit DoublePlantBlock(const Block &block) : PlantBlock(block) {}

    static bool matches(const std::string &identifier);

    // the grasses give way to a block placed on either half, the flowers do not
    bool canBeReplaced(const BlockState &state) const override;

    bool canPlaceAt(Level &level, const Vector3i &position, int blockFace) const override;

    bool canSurvive(Level &level, const Vector3i &position, const BlockState &state) const override;

    std::vector<BlockPlacementEntry> getPlacementBlocks(Level &level, const Vector3i &position, const BlockState &state,
                                                        int playerFacing) const override;

    // a lower half put by a command or a script brings its upper half
    void onPlacedInLevel(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                         const BlockState &state) const override;

    std::vector<Vector3i> getAffectedBlocks(Level &level, const Vector3i &position,
                                            const BlockState &state) const override;

    // a tall flower drops another one, the grasses take nothing
    bool onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const BlockState &state,
                        ServerPlayer *player, bool rapid) const override;

    bool getDrops(const BlockState &state, const ItemStack &tool, int32_t fortuneLevel,
                  std::vector<BlockDrop> &drops) const override;
};
