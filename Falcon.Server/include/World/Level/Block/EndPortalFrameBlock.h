#pragma once

#include "World/Level/Block/Block.h"

#include <string>

class EndPortalFrameBlock final : public Block {
public:
    explicit EndPortalFrameBlock(const Block &block) : Block(block) {}

    static bool matches(const std::string &identifier);

    bool onInteract(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                    const BlockState &state) const override;

    int getComparatorSignal(Level &level, const Vector3i &position, const BlockState &state) const override;

    bool resistsWither(bool charging) const override {
        (void) charging;
        return true;
    }

    static bool tryCompletePortal(Level &level, const Vector3i &framePosition, ServerNetworkHandler *owner,
                                  const ServerPlayer *player = nullptr);
};
