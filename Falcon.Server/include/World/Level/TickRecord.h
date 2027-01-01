#pragma once

#include "World/Level/BlockTickingQueue.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

class LevelChunk;

// the PendingTicks and RandomTicks records of a chunk, read and written in place: a chunk may hold thousands of
// ticks, and a Tag for each took most of the server tick
class TickRecord {
public:
    // false when the record is damaged or holds no list
    static bool read(const std::string &record, std::vector<BlockTickingQueue::Entry> &entries, int64_t &currentTick);

    static std::string write(const std::vector<BlockTickingQueue::Entry> &entries, int64_t currentTick);

    // one record with the ticks of both, on the clock of the first
    static std::string merge(const std::string &first, const std::string &second);

    // a tick the block at this place of a generated chunk waits for, `delay` after the chunk joins the level
    static void queue(LevelChunk &chunk, int32_t x, int32_t y, int32_t z, const Block *block, int32_t delay);

    // the ticks of a record that are in this chunk, empty without one
    static std::string ofChunk(const std::string &record, int32_t chunkX, int32_t chunkZ);

    // the ticks a record says it holds, without reading them
    static size_t count(const std::string &record);
};
