#pragma once

#include "World/Level/Block/PlantBlock.h"

// petals, wildflowers and leaf litter, one to four in a block
class FlowerBedBlock : public PlantBlock {
public:
    using PlantBlock::PlantBlock;

    static bool matches(const std::string &identifier);
};
