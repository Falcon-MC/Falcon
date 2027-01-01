#pragma once

#include "World/Level/Block/Block.h"

#include <string>

class Actor;

class PressurePlateBlock final : public Block {
public:
    explicit PressurePlateBlock(const Block &block) : Block(block) {}

    static bool matches(const std::string &identifier);

    bool canPlaceAt(Level &level, const Vector3i &position, int blockFace) const override;

    bool canSurvive(Level &level, const Vector3i &position, const BlockState &state) const override;

    bool isSignalSource() const override;

    int getSignalForEntityCount(int count) const;

    // stone plates feel mobs and players only, no plate feels an experience orb
    bool feels(const Actor &actor) const;

    bool isWeighted() const;

    // a plate that is not weighted shows 1 while it is down, for a full signal
    int shownFor(int strength) const;

    int strengthOf(const BlockState &state) const;

    int getRecheckTicks() const;
};
