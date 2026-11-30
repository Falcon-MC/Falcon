#pragma once

#include "World/Level/Block/Block.h"

#include <string>

// Education Edition's heat block: melts the ice and snow layers near it as a torch would, without light
class ChemicalHeatBlock final : public Block {
public:
    explicit ChemicalHeatBlock(const Block &block) : Block(block) {}

    static bool matches(const std::string &identifier);

    void onPlacedInLevel(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                         const BlockState &state) const override;

    void onScheduledUpdate(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                           const BlockState &state) const override;

    bool hasRandomTick() const override {
        return true;
    }

    void onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                      const BlockState &state) const override;

private:
    static void _melt(Level &level, const Vector3i &position);
};
