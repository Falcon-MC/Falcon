#pragma once

#include "World/Level/Block/Block.h"

#include <string>

class FireBlock final : public Block {
public:
    explicit FireBlock(const Block &block) : Block(block) {}

    static bool matches(const std::string &identifier);

    bool canBeReplaced(const BlockState &state) const override;

    bool suppressesFreezing() const override {
        return true;
    }

    bool hasDynamicShape() const override {
        return true;
    }

    bool hearsActorsInside() const override {
        return true;
    }

    void onActorInside(ServerNetworkHandler &owner, Actor &actor, const Vector3i &position,
                       const BlockState &state) const override;

    BlockState updateShape(Level &level, const Vector3i &position, const BlockState &state) const override;
};
