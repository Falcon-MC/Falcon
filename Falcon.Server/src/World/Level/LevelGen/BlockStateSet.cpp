#include "World/Level/LevelGen/BlockStateSet.h"

#include "World/Level/Block/BlockPaletteRegistry.h"
#include "World/Level/Block/VanillaBlocks.h"

#include <memory>
#include <vector>

BlockStateSet::BlockStateSet(std::initializer_list<std::string> identifiers) {
    std::unordered_set<int32_t> hashes;
    for (const std::string &identifier: identifiers)
        _add(hashes, identifier);
    _build(hashes);
}

BlockStateSet BlockStateSet::ofBlocks(const std::function<bool(const Block &)> &matches) {
    BlockStateSet set;
    std::unordered_set<int32_t> hashes;
    for (const std::unique_ptr<Block> &block: VanillaBlocks::getAll()) {
        if (matches(*block))
            _add(hashes, block->getIdentifier());
    }
    set._build(hashes);
    return set;
}

void BlockStateSet::_add(std::unordered_set<int32_t> &hashes, const std::string &identifier) {
    const Block *block = VanillaBlocks::fromIdentifier(identifier);
    if (block != nullptr)
        hashes.insert(block->toBlockState().getHash());

    const std::vector<Tag> *permutations = BlockPaletteRegistry::getInstance().getPermutations(identifier);
    if (permutations == nullptr)
        return;

    for (const Tag &states: *permutations)
        hashes.insert(BlockStateHasher::hash(identifier, states));
}

// Keep at least three empty slots per entry so a miss usually ends on the first probe.
void BlockStateSet::_build(const std::unordered_set<int32_t> &hashes) {
    std::size_t size = 4;
    while (size < hashes.size() * 4)
        size *= 2;
    mTable.resize(size);
    for (int32_t hash: hashes) {
        if (hash == 0) {
            mHasZero = true;
            continue;
        }
        std::size_t slot = (uint32_t) hash & (size - 1);
        while (mTable[slot] != 0)
            slot = (slot + 1) & (size - 1);
        mTable[slot] = hash;
    }
}
