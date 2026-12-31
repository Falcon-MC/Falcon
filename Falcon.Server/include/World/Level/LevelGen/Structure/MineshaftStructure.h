#pragma once

#include "World/Level/LevelGen/Structure/StructurePiece.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

class ChunkGenerator;
class Level;
class LevelChunk;

namespace MineshaftStructure {
    enum class Type {
        Room,
        Corridor,
        Crossing,
        Stairs
    };

    struct Piece : StructurePiece {
        Piece(Type type, const Box &box, int32_t direction, int32_t depth)
                : StructurePiece(box, direction), mType(type), mDepth(depth) {}

        Type mType;
        int32_t mDepth;
        bool mRails = false;
        bool mSpiders = false;
        std::vector<Box> mDoorways;
    };

    struct Plan {
        StructurePiece::Box mBounds;
        bool mMesa;
        std::vector<Piece> mPieces;
    };

    struct IndexedPlan {
        Plan mPlan;
        std::vector<std::vector<std::size_t>> mPiecesByChunk;

        explicit IndexedPlan(Plan layout);
        std::size_t slot(int32_t x, int32_t z) const;
    };

    std::shared_ptr<const IndexedPlan> indexedPlan(const ChunkGenerator &generator, int32_t chunkX, int32_t chunkZ);

    std::optional<Plan> plan(const ChunkGenerator &generator, int32_t chunkX, int32_t chunkZ);
    // the box around all the pieces of a mineshaft holds the block
    bool contains(const ChunkGenerator &generator, int32_t x, int32_t y, int32_t z);
    void place(const ChunkGenerator &generator, Level &level, LevelChunk &chunk);
}
