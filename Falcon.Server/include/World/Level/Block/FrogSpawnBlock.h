#pragma once

#include "World/Level/Block/Block.h"

class FrogSpawnBlock : public Block {
public:
    explicit FrogSpawnBlock(const Block &block) : Block(block) {}

    static bool matches(const std::string &identifier);
    static bool canRestAt(Level &level, const Vector3i &position);
    static void scheduleHatch(Level &level, const Vector3i &position);

    void onPlaced(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position, const BlockState &state,
                  const ItemStack &usedItem, int blockFace) const override;
    void onNeighbourChanged(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                            const BlockState &state) const override;
    void onScheduledUpdate(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                           const BlockState &state) const override;
};
