#pragma once

#include "Core/Math/Vector3i.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <unordered_map>

class BlockState;

// the blocks a client was shown in place of the world's: kept until it is sent the real ones again
class ShownBlocks {
public:
    static constexpr size_t LAYER_COUNT = 2;
    // about a megabyte for one player
    static constexpr size_t MAX_BLOCKS = 16384;

    bool isEmpty() const {
        return mColumns.empty();
    }

    // each layer of a position counts for one
    size_t size() const {
        return mCount;
    }

    // state: interned; false when the client is already shown MAX_BLOCKS others
    bool show(const Vector3i &position, uint32_t layer, const BlockState *state);

    // true when the client was shown another block there
    bool forget(const Vector3i &position, uint32_t layer);

    // column: ChunkStreamHandler::packChunk
    void forgetColumn(int64_t column);

    void forgetSubChunk(int64_t column, int32_t subChunkY);

    void clear();

    // null: the client shows the world's block; layer: 0 or 1
    const BlockState *find(int32_t x, int32_t y, int32_t z, int layer = 0) const;

private:
    using Layers = std::array<const BlockState *, LAYER_COUNT>;
    using Column = std::unordered_map<uint32_t, Layers>;

    std::unordered_map<int64_t, Column> mColumns;
    size_t mCount = 0;
};
