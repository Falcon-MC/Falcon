#pragma once

#include "World/Level/Block/ReplaceableBlock.h"

class VineBlock : public ReplaceableBlock {
public:
    explicit VineBlock(const Block &block) : ReplaceableBlock(block) {}

    static bool matches(const std::string &identifier);

    bool isClimbable() const override {
        return true;
    }

    bool canPlaceAt(Level &level, const Vector3i &position, int blockFace) const override;

    BlockState applyPlacementOrientation(const BlockState &state, const BlockPlacementContext &context) const override;

    void onNeighbourChanged(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                            const BlockState &state) const override;

    void onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                      const BlockState &state) const override;

    bool hasRandomTick() const override {
        return true;
    }

private:
    static bool canSpread(Level &level, const Vector3i &position);

    static void putVine(Level &level, const Vector3i &source, const Vector3i &position, int32_t bits);

    static void putVineOnHorizontalFace(Level &level, const Vector3i &source, const Vector3i &position, int32_t bits);
};
