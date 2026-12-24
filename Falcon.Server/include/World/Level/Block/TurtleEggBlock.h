#pragma once

#include "World/Level/Block/Block.h"

#include <string>

class TurtleEggBlock : public Block {
public:
    explicit TurtleEggBlock(const Block &block) : Block(block) {}

    static bool matches(const std::string &identifier);

    bool canPlaceAt(Level &level, const Vector3i &position, int blockFace) const override;

    PlacementMergeResult mergePlacement(Level &level, const Vector3i &clickedPosition, int blockFace,
                                        const Vector3f &clickPosition, Vector3i &position,
                                        BlockState &state) const override;

    // a player takes one egg at a time
    BlockState getStateLeftByPlayer(Level &level, const ServerPlayer &player, const Vector3i &position,
                                    const ItemStack &tool) const override;

    void onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                      const BlockState &state) const override;

    bool hasRandomTick() const override {
        return true;
    }

    static void breakEgg(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const BlockState &state);

private:
    static bool isHatchingTime(Level &level);

    static void hatch(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const BlockState &state);
};
