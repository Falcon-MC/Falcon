#pragma once

#include "World/Level/Block/Block.h"

class BrittleIceBlock final : public Block {
public:
    explicit BrittleIceBlock(const Block &block) : Block(block) {}

    static bool matches(const std::string &identifier);

    void onStepOn(ServerNetworkHandler &owner, Actor &actor, const Vector3i &position,
                  const BlockState &state) const override;

    bool queuedTickRequiresNeighbours() const override {
        return false;
    }
};
