#pragma once

#include "World/Level/Block/ColumnPlantBlock.h"

class ChorusFlowerBlock : public ColumnPlantBlock {
public:
    explicit ChorusFlowerBlock(const Block &block) : ColumnPlantBlock(block) {}

    static bool matches(const std::string &identifier);

    bool canSurvive(Level &level, const Vector3i &position, const BlockState &state) const override;

    void onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                      const BlockState &state) const override;

    bool hasRandomTick() const override {
        return true;
    }

protected:
    // the flower only drops when it is broken itself
    bool dropsWithoutSupport() const override {
        return false;
    }

private:
    static bool allNeighboursEmpty(Level &level, const Vector3i &position, int32_t exceptFace);

};
