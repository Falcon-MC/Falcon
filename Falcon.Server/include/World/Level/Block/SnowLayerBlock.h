#pragma once

#include "World/Level/Block/Block.h"

#include <string>

class SnowLayerBlock final : public Block {
public:
    explicit SnowLayerBlock(const Block &block) : Block(block) {}

    static bool matches(const std::string &identifier);

    // whether a layer can rest on `below`: the game checks it before placing a layer
    static bool canRestOn(const BlockState &below);

    // the layers stacked from the block down, a snow block counting 8: the game looks `blocks` blocks further down
    // at most
    static int getSnowDepth(Level &level, Vector3i position, int blocks);

    bool canBeReplaced(const BlockState &state) const override;

    bool shapesCollisionPerActor() const override {
        return true;
    }

    bool getCollisionShape(const BlockState &state, const Actor *actor, AxisAlignedBB &shape) const override;

    bool staysUnderPlacedActor() const override {
        return true;
    }

    bool canPlaceAt(Level &level, const Vector3i &position, int blockFace) const override;

    // only the block under the layer: the game ignores the other neighbours
    bool watchesNeighbour(const Vector3i &position, const BlockState &state, const Vector3i *changed) const override;

    void onNeighbourChanged(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                            const BlockState &state) const override;

    void onPlacedInLevel(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                         const BlockState &state) const override;

    void onScheduledUpdate(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                           const BlockState &state) const override;

    // the game adds a landing layer to the layer it lands on, up to 8 layers, the rest in the block above
    bool placeLanded(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const BlockState &state,
                     const std::function<bool(const Vector3i &, BlockState &)> &allows,
                     bool &placed) const override;

    PlacementMergeResult mergePlacement(Level &level, const Vector3i &clickedPosition, int blockFace,
                                        const Vector3f &clickPosition, Vector3i &position,
                                        BlockState &state) const override;

    void onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                      const BlockState &state) const override;

    bool hasRandomTick() const override {
        return true;
    }
};
