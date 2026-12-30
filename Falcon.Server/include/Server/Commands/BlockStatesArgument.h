#pragma once

#include "Core/NBT/Tag.h"
#include "World/Level/Block/BlockState.h"

#include <string>

// the ["state"=value,...] a block command takes after the name of a block
class BlockStatesArgument {
public:
    static bool isToken(const std::string &token);

    // sets the states on block and gathers those the command names; false for one the block does not have
    static bool parse(const std::string &token, BlockState &block, Tag &specified);

    // the states the command left out may have any value
    static bool matches(const BlockState &actual, const Tag &expected);
};
