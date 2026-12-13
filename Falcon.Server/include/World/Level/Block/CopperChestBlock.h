#pragma once

#include "World/Level/Block/ChestBlock.h"

#include <string>

// the eight copper chests: four stages, waxed or not
class CopperChestBlock final : public ChestBlock {
public:
    explicit CopperChestBlock(const Block &block) : ChestBlock(block) {}

    static bool matches(const std::string &identifier);

    Kind getKind() const override {
        return Kind::Copper;
    }

    // the game seats pets on the plain chest only
    bool seatsPet(Level &level, const Vector3i &position, const BlockState &state) const override {
        (void) level;
        (void) position;
        (void) state;
        return false;
    }
};
