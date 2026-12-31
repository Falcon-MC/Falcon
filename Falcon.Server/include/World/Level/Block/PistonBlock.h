#pragma once

#include "World/Level/Block/FacingMachineBlock.h"

#include <string>

class PistonBlock final : public FacingMachineBlock {
public:
    explicit PistonBlock(const Block &block) : FacingMachineBlock(block) {}

    static bool matches(const std::string &identifier);

    const char *getBlockActorId() const override;

    // the client draws the head of a piston from its block actor, one that never moved included
    void onPlacedInLevel(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                         const BlockState &state) const override;

    void onBroken(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                  const BlockState &state) const override;
};
