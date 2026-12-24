#pragma once

#include "World/Level/Block/Block.h"

class IceBlock : public Block {
public:
    explicit IceBlock(const Block &block) : Block(block) {}

    static constexpr const char *IDENTIFIER = "minecraft:ice";

    static bool matches(const std::string &identifier);

    // ice broken by hand, frosted ice too, turns into water: not with Silk Touch, in creative or in the Nether, nor
    // over a block that neither holds nor is a liquid
    static bool meltsWhenBroken(Level &level, const ServerPlayer &player, const Vector3i &position,
                                const ItemStack &tool);

    BlockState getStateLeftByPlayer(Level &level, const ServerPlayer &player, const Vector3i &position,
                                    const ItemStack &tool) const override;

    void onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                      const BlockState &state) const override;

    bool hasRandomTick() const override {
        return true;
    }

    bool isIceMaterial() const override {
        return true;
    }
};
