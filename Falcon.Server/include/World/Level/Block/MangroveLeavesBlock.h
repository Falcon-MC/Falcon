#pragma once

#include "World/Level/Block/LeavesBlock.h"

// hangs a young propagule below itself
class MangroveLeavesBlock : public LeavesBlock {
public:
    using LeavesBlock::LeavesBlock;

    static bool matches(const std::string &identifier);

    bool onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const BlockState &state,
                        ServerPlayer *player, bool rapid) const override;
};
