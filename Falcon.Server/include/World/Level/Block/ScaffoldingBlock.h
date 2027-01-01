#pragma once

#include "World/Level/Block/Block.h"

#include <string>

class ScaffoldingBlock final : public Block {
public:
    explicit ScaffoldingBlock(const Block &block) : Block(block) {}

    static bool matches(const std::string &identifier);

    bool isClimbable() const override {
        return true;
    }

    BlockTraversal getTraversal() const override {
        return BlockTraversal::Scaffolding;
    }

    // nothing from the side or from below: a full cube under a mover already above it that isn't climbing down
    bool getMoverCollisionShapes(const BlockState &state, const Vector3i &position, const AxisAlignedBB &mover,
                                 bool descending, std::vector<AxisAlignedBB> &shapes) const override;

    // the same rule for every other query made for an actor, such as whether it fits standing up
    bool getCollisionShapeAt(const BlockState &state, const Vector3i &position, const Actor *actor,
                             AxisAlignedBB &shape) const override;

    Vector3i resolvePlacementPosition(Level &level, const Vector3i &position, int blockFace) const override;

    bool canPlaceAt(Level &level, const Vector3i &position, int blockFace) const override;

    void onPlacing(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                   BlockState &state) const override;

    // a command or a script puts it with any state: it reads its support at once, and falls two ticks later when nothing
    // holds it
    void onPlacedInLevel(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                         const BlockState &state) const override;

    bool isUnstable(const BlockState &state) const;

    void markChecked(Level &level, const Vector3i &position, const BlockState &state) const;

    void onPlaced(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position, const BlockState &state,
                  const ItemStack &usedItem, int blockFace) const override;

    void onNeighbourChanged(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                            const BlockState &state) const override;

private:
    // its state for what is around it now: the distance to a floor through the scaffolding, and the bottom frame
    BlockState _supported(Level &level, const Vector3i &position, const BlockState &state) const;
};
