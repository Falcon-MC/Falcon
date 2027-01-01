#include "World/Level/LevelGen/Overworld/Feature/EdgeWaterTicks.h"

#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/TickRecord.h"

#include <algorithm>
#include <cstdint>
#include <vector>

void EdgeWaterTicks::apply(LevelChunk &chunk) {
    static const Block *const water = VanillaBlocks::fromIdentifier(BlockNames::WATER);
    std::vector<BlockTickingQueue::Entry> ticks;
    for (int32_t x = 0; x < 16; ++x) {
        for (int32_t z = 0; z < 16; z += x == 0 || x == 15 ? 1 : 15) {
            const int32_t top = std::min((int32_t) chunk.getHeight(x, z), LevelChunk::MAX_Y);
            bool onWater = false;
            for (int32_t y = LevelChunk::MIN_Y; y <= top; ++y) {
                const bool isWater = chunk.getBlock(x, y, z).mName == BlockNames::WATER;
                if (isWater && !onWater)
                    ticks.push_back({chunk.getX() * 16 + x, y, chunk.getZ() * 16 + z, 0, 1, water});
                onWater = isWater;
            }
        }
    }
    if (!ticks.empty())
        chunk.setPendingTicks(TickRecord::merge(chunk.getPendingTicks(), TickRecord::write(ticks, 0)));
}
