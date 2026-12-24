#pragma once

#include "World/Level/Block/Block.h"

class WaterlilyBlock : public Block {
public:
    explicit WaterlilyBlock(const Block &block) : Block(block) {}

    static bool matches(const std::string &identifier);

    Vector3i resolvePlacementPosition(Level &level, const Vector3i &position, int blockFace) const override;

    bool canPlaceAt(Level &level, const Vector3i &position, int blockFace) const override;

    bool canSurvive(Level &level, const Vector3i &position, const BlockState &state) const override;

    bool hearsActorsInside() const override {
        return true;
    }

    void onActorInside(ServerNetworkHandler &owner, Actor &actor, const Vector3i &position,
                       const BlockState &state) const override;
};
