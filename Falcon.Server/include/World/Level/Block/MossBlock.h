#pragma once

#include "World/Level/Block/Block.h"

// spreads over the stone and dirt around, with what grows on it
class MossBlock : public Block {
public:
    explicit MossBlock(const Block &block) : Block(block) {}

    static bool matches(const std::string &identifier);

    bool onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const BlockState &state,
                        ServerPlayer *player, bool rapid) const override;
};
