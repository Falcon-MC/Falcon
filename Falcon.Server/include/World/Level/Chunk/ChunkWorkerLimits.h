#pragma once

#include "World/Level/Chunk/ChunkWorker.h"
#include "World/Level/LevelGen/ChunkGenerator.h"

namespace ChunkWorkerLimits {
    inline size_t outstandingGeneration(const ChunkGenerator &generator) {
        // Keep more requests available when the generator skips decoration.
        return generator.hasDecoration() ? ChunkWorker::MAX_OUTSTANDING_GENERATION
                                         : 2 * ChunkWorker::MAX_OUTSTANDING_GENERATION;
    }
}
