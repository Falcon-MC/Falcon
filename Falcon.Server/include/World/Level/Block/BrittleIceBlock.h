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

    // not solid, yet the game pushes items out of it like out of a solid block
    bool pushesItemsOut(const BlockState &state) const override {
        (void) state;
        return true;
    }

private:
    void crack(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const BlockState &state,
               bool source) const;
};
