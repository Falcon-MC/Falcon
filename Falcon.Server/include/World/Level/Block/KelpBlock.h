#pragma once

#include "World/Level/Block/ColumnPlantBlock.h"

class KelpBlock : public ColumnPlantBlock {
public:
    explicit KelpBlock(const Block &block) : ColumnPlantBlock(block) {}

    static bool matches(const std::string &identifier);

    bool canSurvive(Level &level, const Vector3i &position, const BlockState &state) const override;

    void onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                      const BlockState &state) const override;

    bool hasRandomTick() const override {
        return true;
    }
};
