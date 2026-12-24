#pragma once

#include "World/Level/Block/Block.h"

class FrostedIceBlock : public Block {
public:
    explicit FrostedIceBlock(const Block &block) : Block(block) {}

    static constexpr const char *IDENTIFIER = "minecraft:frosted_ice";

    static bool matches(const std::string &identifier);

    static int32_t nextMeltDelay();

    BlockState getStateLeftByPlayer(Level &level, const ServerPlayer &player, const Vector3i &position,
                                    const ItemStack &tool) const override;

    bool isIceMaterial() const override {
        return true;
    }

    // not solid, yet the game pushes items out of it like out of a solid block
    bool pushesItemsOut(const BlockState &state) const override {
        (void) state;
        return true;
    }

    void onScheduledUpdate(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                           const BlockState &state) const override;

    // the game sets frosted ice and nothing more, frost walker as a trail: the ice schedules its own melt
    void onPlacedInLevel(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                         const BlockState &state) const override;

private:
    static int countFrostedNeighbours(Level &level, const Vector3i &position);

    static bool shouldMelt(Level &level, const Vector3i &position, const BlockState &state);

    static void slightlyMelt(Level &level, const Vector3i &position, const BlockState &state, bool source);
};
