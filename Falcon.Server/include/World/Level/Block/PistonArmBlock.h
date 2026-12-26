#pragma once

#include "World/Level/Block/Block.h"

#include <string>

// the head of an extended piston, a block of its own: it goes with its piston, whichever is broken
class PistonArmBlock final : public Block {
public:
    explicit PistonArmBlock(const Block &block) : Block(block) {}

    static bool matches(const std::string &identifier);

    void onPlayerWillDestroy(ServerNetworkHandler &owner, ServerPlayer &player, Level &level, const Vector3i &position,
                             const BlockState &state) const override;

    void onBroken(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                  const BlockState &state) const override;
};
