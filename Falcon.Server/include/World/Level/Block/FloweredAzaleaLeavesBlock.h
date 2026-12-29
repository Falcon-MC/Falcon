#pragma once

#include "World/Level/Block/LeavesBlock.h"

class FloweredAzaleaLeavesBlock final : public LeavesBlock {
public:
    using LeavesBlock::LeavesBlock;

    static bool matches(const std::string &identifier);
};
