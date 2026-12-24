#pragma once

#include "World/Level/Block/Block.h"

// hangs roots below itself
class RootedDirtBlock : public Block {
public:
    explicit RootedDirtBlock(const Block &block) : Block(block) {}

    static bool matches(const std::string &identifier);

    bool onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const BlockState &state,
                        ServerPlayer *player, bool rapid) const override;
};
