#pragma once

#include "World/Level/BlockTickingQueue.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// the PendingTicks and RandomTicks records of a chunk, read and written in place: a chunk may hold thousands of
// ticks, and a Tag for each took most of the server tick
class TickRecord {
public:
    // false when the record is damaged or holds no list
    static bool read(const std::string &record, std::vector<BlockTickingQueue::Entry> &entries, int64_t &currentTick);

    static std::string write(const std::vector<BlockTickingQueue::Entry> &entries, int64_t currentTick);

    // the ticks a record says it holds, without reading them
    static size_t count(const std::string &record);
};
