#include "World/Level/BlockTickingQueue.h"
#include "Core/NBT/NbtIo.h"
#include "Core/NBT/Tag.h"
#include "Core/Utility/BinaryStream.h"
#include "World/Level/Block/Block.h"
#include "World/Level/Block/BlockState.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/TickRecord.h"

#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
    // looked up at run time: block classes register during static initialisation
    const Block *water() {
        return VanillaBlocks::fromIdentifier("minecraft:water");
    }

    const Block *lava() {
        return VanillaBlocks::fromIdentifier("minecraft:lava");
    }

    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    std::vector<Vector3i> runTick(BlockTickingQueue &queue, int64_t tick, const std::vector<int64_t> &columns) {
        std::vector<Vector3i> fired;
        queue.beginTick(tick);
        for (int64_t column: columns) {
            queue.tickColumn(
                    tick, column, [&](const Vector3i &position, const Block *) { fired.push_back(position); },
                    [](int32_t, int32_t) { return true; });
        }
        queue.endTick();
        return fired;
    }

    void dueOrder() {
        BlockTickingQueue queue;
        const std::vector<int64_t> columns{BlockTickingQueue::column(0, 0)};
        queue.add(Vector3i(1, 64, 1), water(), 5);
        queue.add(Vector3i(2, 64, 2), water(), 3);
        require(runTick(queue, 3, columns).size() == 1, "only the tick due at 3 runs at 3");
        require(runTick(queue, 4, columns).empty(), "nothing is due at 4");
        const std::vector<Vector3i> fired = runTick(queue, 5, columns);
        require(fired.size() == 1 && fired[0].x == 1, "the tick due at 5 runs at 5");
    }

    void duplicates() {
        BlockTickingQueue queue;
        const Vector3i position(3, 64, 3);
        queue.add(position, water(), 5);
        queue.add(position, water(), 5);
        require(queue.isPending(position, water(), 5), "a queued tick is pending");
        require(!queue.isPending(position, lava(), 5), "another block's tick is not");
        require(queue.getScheduledCount() == 2, "the game keeps both copies");
        require(runTick(queue, 5, {BlockTickingQueue::column(0, 0)}).size() == 2, "both copies run");
        require(!queue.isPending(position, water(), 5), "nothing waits once both ran");
    }

    void chunkBudget() {
        BlockTickingQueue queue;
        for (int32_t index = 0; index < 150; ++index)
            queue.add(Vector3i(index % 16, 64 + index / 16, 0), water(), 1);
        const std::vector<int64_t> columns{BlockTickingQueue::column(0, 0)};
        require(runTick(queue, 1, columns).size() == BlockTickingQueue::MAX_TICKS_PER_CHUNK,
                "a chunk runs at most 100 ticks a tick");
        require(runTick(queue, 2, columns).size() == 50, "the rest runs on the next tick");
    }

    // a flooded chunk stops at its limit, the others go on, and it takes ticks again once some have run
    void chunkLimit() {
        BlockTickingQueue queue;
        queue.setLimit(200);
        for (int32_t index = 0; index < 1000; ++index)
            queue.add(Vector3i(index % 16, 64 + index / 16, 0), water(), 1);
        require(queue.getScheduledCount() == 200, "a chunk went over its limit");
        queue.add(Vector3i(16, 64, 0), water(), 1);
        require(queue.getScheduledCount() == 201, "a full chunk stopped the one beside it");
        const std::vector<int64_t> columns{BlockTickingQueue::column(0, 0)};
        require(runTick(queue, 1, columns).size() == BlockTickingQueue::MAX_TICKS_PER_CHUNK, "a full chunk stopped");
        queue.add(Vector3i(0, 64, 0), water(), 1);
        require(queue.getScheduledCount() == 102, "a chunk that caught up refuses ticks");
    }

    void liquidWaitsForNeighbours() {
        BlockTickingQueue queue;
        const Vector3i position(8, 64, 8);
        const int64_t column = BlockTickingQueue::column(0, 0);
        queue.add(position, water(), 1);
        size_t fired = 0;
        queue.beginTick(1);
        queue.tickColumn(
                1, column, [&](const Vector3i &, const Block *) { ++fired; },
                [](int32_t x, int32_t z) { return x == 0 && z == 0; });
        queue.endTick();
        require(fired == 0 && queue.isPending(position, water(), 0), "water ran without its neighbours");
        require(runTick(queue, 2, {column}).size() == 1, "water did not resume once its neighbours loaded");
    }

    void laggingColumn() {
        BlockTickingQueue queue;
        const int64_t first = BlockTickingQueue::column(0, 0);
        const int64_t second = BlockTickingQueue::column(1, 0);
        queue.add(Vector3i(0, 64, 0), water(), 1);
        queue.beginTick(1);
        queue.tickColumn(
                1, first,
                [&](const Vector3i &, const Block *) {
                    // a chunk later in the order has not had its turn: its clock still reads the last tick
                    queue.add(Vector3i(16, 64, 0), water(), 5);
                },
                [](int32_t, int32_t) { return true; });
        queue.tickColumn(1, second, [](const Vector3i &, const Block *) {}, [](int32_t, int32_t) { return true; });
        queue.endTick();
        require(runTick(queue, 5, {first, second}).size() == 1, "the waiting chunk counts from the last tick");
    }

    void randomClock() {
        BlockTickingQueue queue(true);
        const int64_t first = BlockTickingQueue::column(0, 0);
        queue.add(Vector3i(0, 64, 0), water(), 2);
        const auto runAt = [&](int64_t tick, int32_t speed) {
            size_t fired = 0;
            queue.beginTick(tick, speed);
            queue.tickColumn(
                    tick, first, [&](const Vector3i &, const Block *) { ++fired; },
                    [](int32_t, int32_t) { return true; });
            queue.endTick();
            return fired;
        };
        require(runAt(1, 0) == 0 && runAt(2, 0) == 0, "a random tick speed of 0 stops the second queue");
        require(runAt(3, 1) == 0, "the second queue moves one step a tick at speed 1");
        require(runAt(4, 1) == 1, "the tick runs once its own clock reaches it");
    }

    void persistence() {
        Level level("tick-queue-test", 2, 1);
        LevelChunk &chunk = level.getChunk(0, 0);
        level.setActiveColumns({BlockTickingQueue::column(0, 0)});
        Tag states = Tag::ofCompound();
        states.putInt("liquid_depth", 0);
        level.setBlockState(8, 200, 8, BlockState("minecraft:water", states));
        level.scheduleFluidTick(Vector3i(8, 200, 8), 5);
        const size_t queued = level.getScheduledFluidCount();
        require(queued > 0, "the water waits for its tick");

        LiquidPhysicsSystem &liquids = level.getLiquidPhysics();
        require(liquids.savePendingTicks(chunk), "a chunk with ticks gets a PendingTicks record");
        const std::string record = chunk.getPendingTicks();
        require(!record.empty(), "the record holds the ticks");
        liquids.dropPendingTicks(0, 0);
        require(level.getScheduledFluidCount() == 0, "an unloaded chunk keeps no ticks in memory");
        liquids.loadPendingTicks(chunk);
        require(level.getScheduledFluidCount() == queued, "the record brings every tick back");
        require(!liquids.savePendingTicks(chunk) && chunk.getPendingTicks() == record,
                "a reloaded queue saves the same record");
    }

    // the record written in place is the one its tags would give
    void recordBytes() {
        const std::vector<BlockTickingQueue::Entry> entries{{-5, -60, 300, 0, 12345678901, water()},
                                                            {7, 319, -8, 0, -2, lava()},
                                                            {1, 2, 3, 0, 4, water()}};
        std::vector<Tag> list;
        for (const BlockTickingQueue::Entry &entry: entries) {
            Tag tick = Tag::ofCompound();
            tick.putInt("x", entry.x);
            tick.putInt("y", entry.y);
            tick.putInt("z", entry.z);
            tick.put("blockState", entry.block->toBlockState().toNbt());
            tick.putLong("time", entry.due);
            list.push_back(tick);
        }
        Tag root = Tag::ofCompound();
        root.put("tickList", Tag::ofList(Tag::Type::Compound, list));
        root.putInt("currentTick", -77);
        BinaryStream stream;
        NbtIo::writeTag(stream, root, NbtVariant::LittleEndian);

        const std::string record = TickRecord::write(entries, -77);
        require(record == stream.getBuffer(), "the record differs from its tags");
        require(TickRecord::count(record) == 3, "the record holds three ticks");

        std::vector<BlockTickingQueue::Entry> read;
        int64_t currentTick = 0;
        require(TickRecord::read(record, read, currentTick) && currentTick == -77 && read.size() == 3,
                "the record does not read back");
        for (size_t i = 0; i < read.size(); ++i)
            require(read[i].x == entries[i].x && read[i].y == entries[i].y && read[i].z == entries[i].z
                            && read[i].due == entries[i].due && read[i].block == entries[i].block,
                    "a tick changed in its record");
        const std::string merged = TickRecord::merge(record, TickRecord::write({{9, 9, 9, 0, 101, water()}}, 100));
        require(TickRecord::read(merged, read, currentTick) && currentTick == -77 && read.size() == 4
                        && read[3].x == 9 && read[3].due == -76,
                "two records did not merge on one clock");
        for (size_t size = 0; size < record.size(); ++size)
            require(!TickRecord::read(record.substr(0, size), read, currentTick) && read.empty(),
                    "a record cut short was read");
    }

    // a chunk out of reach keeps its record as it came, and its ticks are late once it is reached
    void leftColumn() {
        Level level("tick-queue-left", 2, 1);
        // water waits for the chunks around it
        for (int32_t x = -1; x <= 1; ++x) {
            for (int32_t z = -1; z <= 1; ++z)
                level.getChunk(x, z);
        }
        LevelChunk &chunk = level.getChunk(0, 0);
        LiquidPhysicsSystem &liquids = level.getLiquidPhysics();
        liquids.dropPendingTicks(0, 0);
        const std::string record = TickRecord::write({{1, 200, 1, 0, 105, water()}, {2, 200, 1, 0, 500, water()}}, 100);
        chunk.setPendingTicks(record);
        liquids.loadPendingTicks(chunk);
        require(level.getScheduledFluidCount() == 2, "ticks left in their record are counted");
        for (int64_t tick = 1; tick <= 50; ++tick)
            liquids.tick(tick, {});
        require(!liquids.savePendingTicks(chunk) && chunk.getPendingTicks() == record,
                "a chunk nothing touched is written again");

        liquids.tick(51, {BlockTickingQueue::column(0, 0)});
        require(liquids.getLastProcessedCount() == 1, "the tick due while the chunk was out of reach did not run");
        require(!liquids.hasTickAt(Vector3i(1, 200, 1)) && liquids.hasTickAt(Vector3i(2, 200, 1), water()),
                "the later tick did not wait");
        require(level.getScheduledFluidCount() == 1, "a read column is counted twice");

        liquids.dropPendingTicks(0, 0);
        chunk.setPendingTicks(record);
        liquids.loadPendingTicks(chunk);
        liquids.queueTick(Vector3i(3, 200, 1), water(), 5);
        require(level.getScheduledFluidCount() == 3, "a new tick lost those in the record");
        liquids.dropPendingTicks(0, 0);
        liquids.loadPendingTicks(chunk);
        liquids.dropPendingTicks(0, 0);
        require(level.getScheduledFluidCount() == 0, "an unloaded chunk keeps a count");
    }

    // past 2000 ticks a chunk's record gives each only once, as the game reads it
    void crowdedRecord() {
        const auto reloaded = [](size_t copies) {
            Level level("tick-queue-crowd", 2, 1);
            LevelChunk &chunk = level.getChunk(0, 0);
            LiquidPhysicsSystem &liquids = level.getLiquidPhysics();
            liquids.dropPendingTicks(0, 0);
            const Block *water = VanillaBlocks::fromIdentifier("minecraft:water");
            for (size_t i = 0; i < copies; ++i)
                liquids.queueTick(Vector3i((int32_t) (i % 10), 200, 1), water, 5);
            liquids.savePendingTicks(chunk);
            liquids.dropPendingTicks(0, 0);
            liquids.loadPendingTicks(chunk);
            require(liquids.hasTickAt(Vector3i(0, 200, 1), water), "the record lost its ticks");
            return level.getScheduledFluidCount();
        };
        require(reloaded(2000) == 2000, "a chunk with 2000 ticks lost some");
        require(reloaded(2001) == 10, "a crowded chunk kept the ticks waiting twice");
    }

    // old Falcon saved falling water as flowing_water at depth 0
    void migration() {
        Level level("tick-queue-migration", 2, 1);
        LevelChunk &chunk = level.getChunk(0, 0);
        Tag falling = Tag::ofCompound();
        falling.putInt("liquid_depth", 0);
        Tag spreading = Tag::ofCompound();
        spreading.putInt("liquid_depth", 3);
        chunk.setBlock(1, 200, 1, BlockState("minecraft:flowing_water", falling));
        chunk.setBlock(2, 200, 1, BlockState("minecraft:flowing_lava", spreading));
        chunk.setBlock(3, 200, 1, BlockState("minecraft:flowing_water", falling));
        level.getLiquidPhysics().dropPendingTicks(0, 0);

        chunk.setNeedsLiquidMigration(false);
        level.getLiquidPhysics().loadPendingTicks(chunk);
        require(chunk.getBlock(1, 200, 1).mName == "minecraft:flowing_water", "a chunk the game wrote stays as it is");

        chunk.setNeedsLiquidMigration(true);
        chunk.clearDirty();
        level.getLiquidPhysics().loadPendingTicks(chunk);
        const BlockState &water = chunk.getBlock(1, 200, 1);
        const BlockState &lava = chunk.getBlock(2, 200, 1);
        require(water.mName == "minecraft:water" && water.mStates.getInt("liquid_depth") == 8,
                "falling water becomes still water at depth 8");
        require(lava.mName == "minecraft:lava" && lava.mStates.getInt("liquid_depth") == 3,
                "spreading lava keeps its depth");
        require(level.getScheduledFluidCount() == 3, "every rewritten block waits for its tick");
        require(chunk.isDirty() && !chunk.needsLiquidMigration(), "the chunk is saved once, migrated");
    }
}

int main() {
    try {
        dueOrder();
        duplicates();
        chunkBudget();
        chunkLimit();
        liquidWaitsForNeighbours();
        laggingColumn();
        randomClock();
        persistence();
        recordBytes();
        leftColumn();
        crowdedRecord();
        migration();
        std::cout << "block ticking queue checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        return 1;
    }
}
