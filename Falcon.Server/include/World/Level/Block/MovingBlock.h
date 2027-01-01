#pragma once

#include "World/Level/Block/Block.h"

#include <string>

// what stands where a piston moves a block to, until that block lands
class MovingBlock final : public Block {
public:
    explicit MovingBlock(const Block &block) : Block(block) {}

    static bool matches(const std::string &identifier);

    const char *getBlockActorId() const override;

    // the piston pushes what is in the way, once, when the move starts
    bool getCollisionShape(const BlockState &state, const Actor *actor, AxisAlignedBB &shape) const override;
};
