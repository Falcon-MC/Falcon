#pragma once

#include "World/Level/Block/SpeleothemBlock.h"

#include <string>

// hangs, stands and falls as pointed dripstone does
class SulfurSpikeBlock final : public SpeleothemBlock {
public:
    explicit SulfurSpikeBlock(const Block &block) : SpeleothemBlock(block) {}

    static bool matches(const std::string &identifier);
};
