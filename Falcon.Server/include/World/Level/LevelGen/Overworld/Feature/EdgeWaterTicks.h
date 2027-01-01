#pragma once

class LevelChunk;

// the last step of the game's chunk post-processing: in the columns along the chunk's border, each water block that
// does not stand on water waits for a tick. Water that ends beside a cave flows into it once the chunk runs
class EdgeWaterTicks {
public:
    static void apply(LevelChunk &chunk);
};
