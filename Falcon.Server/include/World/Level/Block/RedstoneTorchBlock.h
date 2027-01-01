#pragma once

#include "World/Level/Block/TorchBlock.h"

#include <string>

class RedstoneTorchBlock final : public TorchBlock {
public:
    explicit RedstoneTorchBlock(const Block &block) : TorchBlock(block) {}

    static bool matches(const std::string &identifier);

    bool isSignalSource() const override;

    bool isLit() const;

    void onNeighbourChanged(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                            const BlockState &state) const override;

    static BlockState getLitState(const BlockState &state);

    static BlockState getUnlitState(const BlockState &state);
};
