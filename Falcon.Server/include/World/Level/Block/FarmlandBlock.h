#pragma once

#include "World/Level/Block/Block.h"

class FarmlandBlock : public Block {
public:
    explicit FarmlandBlock(const Block &block) : Block(block) {}

    static constexpr const char *IDENTIFIER = "minecraft:farmland";

    static bool matches(const std::string &identifier);

    static bool isMoist(const BlockState &state);

    void onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                      const BlockState &state) const override;

    bool hasRandomTick() const override {
        return true;
    }

    bool getCollisionShape(const BlockState &state, const Actor *actor, AxisAlignedBB &shape) const override;

    void onNeighbourChanged(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                            const BlockState &state) const override;

    void onFallOn(ServerNetworkHandler &owner, Actor &actor, const Vector3i &position, const BlockState &state,
                  float fallDistance) const override;

private:
    // a whole block that lets no light through, and a few that do
    static bool isCoveredBy(const BlockState &above);

    static bool isHydrated(Level &level, const Vector3i &position);

    static bool isNearWater(Level &level, const Vector3i &position);

    static bool isRainingAbove(Level &level, const Vector3i &position);

    static bool maintainsFarmland(Level &level, const Vector3i &position);

    static void turnToDirt(Level &level, const Vector3i &position);
};
