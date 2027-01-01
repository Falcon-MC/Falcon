#pragma once

#include "World/Level/Block/Block.h"

#include <string>

class TripwireHookBlock final : public Block {
public:
    explicit TripwireHookBlock(const Block &block) : Block(block) {}

    static bool matches(const std::string &identifier);

    // held by the block behind it
    bool canSurvive(Level &level, const Vector3i &position, const BlockState &state) const override;
};
