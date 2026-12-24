#pragma once

#include "World/Level/Block/ColumnPlantBlock.h"

class BambooBlock : public ColumnPlantBlock {
public:
    explicit BambooBlock(const Block &block) : ColumnPlantBlock(block) {}

    static bool matches(const std::string &identifier);

    bool canSurvive(Level &level, const Vector3i &position, const BlockState &state) const override;

    // one more block on top, up to a height that depends on where it stands
    bool onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const BlockState &state,
                        ServerPlayer *player, bool rapid) const override;

    void onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                      const BlockState &state) const override;

    bool hasRandomTick() const override {
        return true;
    }

    bool getCollisionShapeAt(const BlockState &state, const Vector3i &position, const Actor *actor,
                             AxisAlignedBB &shape) const override;

private:
    static int32_t countStalkBelow(Level &level, const Vector3i &position);

    static bool grow(Level &level, const Vector3i &position, const BlockState &state, int32_t height,
                     ServerPlayer *player = nullptr);
};
