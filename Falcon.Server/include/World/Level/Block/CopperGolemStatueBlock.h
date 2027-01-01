#pragma once

#include "World/Level/Block/Block.h"

#include <string>

class CopperGolemStatueBlock final : public Block {
public:
    explicit CopperGolemStatueBlock(const Block &block) : Block(block) {}

    static bool matches(const std::string &identifier);

    const char *getBlockActorId() const override;

    bool onInteract(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                    const BlockState &state) const override;

    void onPlacedInLevel(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                         const BlockState &state) const override;

    void onPlaced(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position, const BlockState &state,
                  const ItemStack &usedItem, int blockFace) const override;

    void onBroken(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                  const BlockState &state) const override;

    bool onActorEvent(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const BlockState &state,
                      const std::string &event, MobActor &source) const override;

    int getComparatorSignal(Level &level, const Vector3i &position, const BlockState &state) const override;
};
