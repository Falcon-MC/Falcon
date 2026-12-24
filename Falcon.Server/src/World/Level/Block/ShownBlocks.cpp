#include "World/Level/Block/ShownBlocks.h"

#include "Network/Handler/ChunkStreamHandler.h"

#include <algorithm>

namespace {
    int64_t columnOf(int32_t x, int32_t z) {
        return ChunkStreamHandler::packChunk(x >> 4, z >> 4);
    }

    // y on 16 bits, then x and z in the chunk on 4 bits each
    uint32_t packBlock(int32_t x, int32_t y, int32_t z) {
        return ((uint32_t) (y & 0xffff) << 8) | ((uint32_t) (x & 15) << 4) | (uint32_t) (z & 15);
    }

    int32_t unpackY(uint32_t block) {
        return (int16_t) (uint16_t) (block >> 8);
    }

    size_t countShown(const std::array<const BlockState *, ShownBlocks::LAYER_COUNT> &layers) {
        return layers.size() - (size_t) std::count(layers.begin(), layers.end(), nullptr);
    }
}

bool ShownBlocks::show(const Vector3i &position, uint32_t layer, const BlockState *state) {
    if (layer >= LAYER_COUNT || state == nullptr)
        return false;
    if (mCount >= MAX_BLOCKS && find(position.x, position.y, position.z, (int) layer) == nullptr)
        return false;

    Layers &layers = mColumns[columnOf(position.x, position.z)][packBlock(position.x, position.y, position.z)];
    if (layers[layer] == nullptr)
        ++mCount;
    layers[layer] = state;
    return true;
}

bool ShownBlocks::forget(const Vector3i &position, uint32_t layer) {
    if (mColumns.empty() || layer >= LAYER_COUNT)
        return false;

    const auto column = mColumns.find(columnOf(position.x, position.z));
    if (column == mColumns.end())
        return false;
    const auto block = column->second.find(packBlock(position.x, position.y, position.z));
    if (block == column->second.end() || block->second[layer] == nullptr)
        return false;

    block->second[layer] = nullptr;
    --mCount;
    if (countShown(block->second) == 0)
        column->second.erase(block);
    if (column->second.empty())
        mColumns.erase(column);
    return true;
}

void ShownBlocks::forgetColumn(int64_t column) {
    const auto found = mColumns.find(column);
    if (found == mColumns.end())
        return;

    for (const auto &block: found->second)
        mCount -= countShown(block.second);
    mColumns.erase(found);
}

void ShownBlocks::forgetSubChunk(int64_t column, int32_t subChunkY) {
    const auto found = mColumns.find(column);
    if (found == mColumns.end())
        return;

    for (auto block = found->second.begin(); block != found->second.end();) {
        if (unpackY(block->first) >> 4 != subChunkY) {
            ++block;
            continue;
        }
        mCount -= countShown(block->second);
        block = found->second.erase(block);
    }
    if (found->second.empty())
        mColumns.erase(found);
}

void ShownBlocks::clear() {
    mColumns.clear();
    mCount = 0;
}

const BlockState *ShownBlocks::find(int32_t x, int32_t y, int32_t z, int layer) const {
    const auto column = mColumns.find(columnOf(x, z));
    if (column == mColumns.end())
        return nullptr;
    const auto block = column->second.find(packBlock(x, y, z));
    return block == column->second.end() ? nullptr : block->second[(size_t) layer];
}
