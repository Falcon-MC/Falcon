#pragma once

#include "World/Level/Block/PlantBlock.h"

class AzaleaBlock : public PlantBlock {
public:
    using PlantBlock::PlantBlock;

    static bool matches(const std::string &identifier);
};
