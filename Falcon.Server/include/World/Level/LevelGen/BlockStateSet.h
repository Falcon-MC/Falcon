#pragma once

#include "World/Level/Block/BlockState.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <string>
#include <unordered_set>
#include <vector>

class Block;

// matched by state hash: one integer lookup in the generation loops instead of names; read-only once built
class BlockStateSet {
public:
    BlockStateSet(std::initializer_list<std::string> identifiers);

    static BlockStateSet ofBlocks(const std::function<bool(const Block &)> &matches);

    bool contains(const BlockState &state) const {
        const int32_t hash = state.getHash();
        if (hash == 0)
            return mHasZero;
        if (mTable.empty())
            return false;

        const std::size_t mask = mTable.size() - 1;
        std::size_t slot = (uint32_t) hash & mask;
        while (mTable[slot] != 0) {
            if (mTable[slot] == hash)
                return true;
            slot = (slot + 1) & mask;
        }
        return false;
    }

private:
    BlockStateSet() = default;

    static void _add(std::unordered_set<int32_t> &hashes, const std::string &identifier);
    void _build(const std::unordered_set<int32_t> &hashes);

    std::vector<int32_t> mTable;
    bool mHasZero = false;
};
