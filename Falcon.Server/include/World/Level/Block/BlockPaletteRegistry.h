#pragma once

#include "Core/NBT/Tag.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

class BlockState;

class BlockPaletteRegistry {
public:
    static BlockPaletteRegistry &getInstance();

    void initialize();

    bool isLoaded() const;

    const Tag *getDefaultStates(const std::string &identifier) const;

    // the states a script gets from a bare block name: a few blocks do not start on their first ones
    const Tag *getScriptStates(const std::string &identifier) const;

    // what /setblock and /fill write for a bare block name
    const Tag *getCommandStates(const std::string &identifier) const;

    bool getDefaultNetworkId(const std::string &identifier, int32_t &out) const;

    const std::vector<std::string> &getBlockNames() const;

    const std::vector<Tag> *getPermutations(const std::string &identifier) const;

    // the vanilla state clients know by this hash
    bool findState(int32_t networkId, BlockState &out) const;

private:
    BlockPaletteRegistry();

    bool mLoaded;
    std::vector<std::string> mBlockNames;
    std::unordered_map<std::string, std::vector<Tag>> mPermutations;
    std::unordered_map<std::string, Tag> mDefaultStates;
    std::unordered_map<std::string, int32_t> mDefaultNetworkId;
    std::unordered_map<std::string, Tag> mScriptStates;
    std::unordered_map<std::string, Tag> mCommandStates;
};
