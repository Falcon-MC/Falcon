#pragma once

#include "World/Level/Block/PlantBlock.h"

// fungi, roots and sprouts, on nylium, soul soil or dirt
class NetherPlantBlock : public PlantBlock {
public:
    using PlantBlock::PlantBlock;

    static bool matches(const std::string &identifier);
};
