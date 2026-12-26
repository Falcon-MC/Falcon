#include "Core/Debug/BedrockLog.h"
#include "Core/Debug/ContentLogEndPoint.h"
#include "Network/ChunkEncodeAhead.h"
#include "Network/ChunkPacketCache.h"
#include "Network/Handler/ChunkStreamHandler.h"
#include "Protocol/Codec/ProtocolCodecRegistry.h"
#include "Protocol/PacketCodecContext.h"
#include "Protocol/Packets/SubChunkPacket.h"
#include "Protocol/Types/BlockDefinitionRegistry.h"
#include "Protocol/Types/BlockNetworkIdMap.h"
#include "Protocol/Types/ItemDefinitionRegistry.h"
#include "World/Level/Block/BlockPaletteRegistry.h"
#include "World/Level/Block/BlockState.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    // block states from the vanilla palette, enough for every network palette width
    const std::vector<BlockState> &states() {
        static const std::vector<BlockState> all = []() {
            std::vector<BlockState> found;
            const BlockPaletteRegistry &palette = BlockPaletteRegistry::getInstance();
            for (const std::string &name: palette.getBlockNames()) {
                const std::vector<Tag> *permutations = palette.getPermutations(name);
                if (permutations == nullptr)
                    continue;
                for (const Tag &permutation: *permutations) {
                    found.emplace_back(name, permutation);
                    if (found.size() >= 400)
                        return found;
                }
            }
            return found;
        }();
        return all;
    }

    struct Shape {
        size_t mDistinctStates;
        int mLowestY;
        int mHighestY;
        bool mSecondLayer;
        bool mMixedBiomes;
    };

    void fill(LevelChunk &chunk, const Shape &shape, uint32_t seed) {
        std::mt19937 random(seed);
        const std::vector<BlockState> &pool = states();
        require(pool.size() >= shape.mDistinctStates, "too few vanilla states for the test");
        std::uniform_int_distribution<size_t> pick(0, shape.mDistinctStates - 1);
        const BlockState water = VanillaBlocks::WATER().toBlockState();
        for (int32_t y = shape.mLowestY; y <= shape.mHighestY; ++y) {
            for (int x = 0; x < 16; ++x) {
                for (int z = 0; z < 16; ++z) {
                    chunk.setBlock(x, y, z, pool[pick(random)]);
                    if (shape.mSecondLayer && random() % 7 == 0)
                        chunk.setBlock(x, y, z, 1, water);
                    if (shape.mMixedBiomes && random() % 5 == 0)
                        chunk.setBiomeAt(x, y, z, (uint32_t) (random() % 40));
                }
            }
        }
    }

    std::vector<Shape> shapes() {
        std::vector<Shape> all;
        for (const size_t distinct: {1u, 2u, 3u, 5u, 9u, 17u, 33u, 65u, 129u, 300u})
            all.push_back(Shape{distinct, 0, 15, false, false});
        all.push_back(Shape{40, -64, 319, true, true});
        all.push_back(Shape{300, -64, -60, true, false});
        all.push_back(Shape{6, 300, 319, false, true});
        all.push_back(Shape{20, 60, 90, true, true});
        return all;
    }

    // what the main thread sends: LevelChunk::encodeNetwork through Level::getChunkData
    std::string encodedOnMain(LevelChunk &chunk, const BlockNetworkIdMap *blockIds) {
        std::string data = chunk.encodeNetwork(blockIds);
        chunk.invalidateNetworkCaches();
        return data;
    }

    std::shared_ptr<BlockNetworkIdMap> translation() {
        auto map = std::make_shared<BlockNetworkIdMap>();
        const std::vector<BlockState> &pool = states();
        for (size_t i = 0; i + 1 < pool.size(); i += 3)
            map->add(pool[i].getHash(), pool[i + 1].getHash());
        return map;
    }

    // the batch cap is checked before copying: the size it reads must be the copy's
    void copySizeKnownBeforeCopy() {
        uint32_t seed = 500;
        for (const Shape &shape: shapes()) {
            LevelChunk chunk(2, 2);
            fill(chunk, shape, seed++);
            const size_t before = chunk.snapshotNetworkBytes();
            require(before == chunk.snapshotNetwork().copiedBytes(),
                    "the size read before copying differs from the copy with " + std::to_string(shape.mDistinctStates)
                            + " states");
            require(before > 0, "a filled chunk reports an empty copy");
        }
        LevelChunk empty(0, 0);
        require(empty.snapshotNetworkBytes() == 0 && empty.snapshotNetwork().copiedBytes() == 0,
                "an empty chunk reports a copy");
    }

    // the batch cap counts the block actors with the copy, and both places they are kept, before keeping anything
    void retainedBytesCountBlockActors() {
        const size_t copy = 70000;
        const size_t actors = 4096;
        require(ChunkEncodeAhead::retainedBytes(false, false, copy, actors) == copy + actors,
                "a job's block actors are left out of the count");
        require(ChunkEncodeAhead::retainedBytes(true, false, copy, actors) == copy + actors + actors,
                "block actors kept for the send and in the job are counted once");
        require(ChunkEncodeAhead::retainedBytes(true, true, copy, actors) == actors,
                "a cached chunk's block actors kept for its send are not counted");
        require(ChunkEncodeAhead::retainedBytes(false, true, copy, actors) == 0,
                "a cached chunk whose block actors are loaded counts bytes it does not keep");

        // a chunk whose copy alone fits but whose block actors push past the cap stays out of the batch
        const size_t used = ChunkEncodeAhead::MAX_COPIED_BYTES_PER_TICK - copy;
        require(used + copy <= ChunkEncodeAhead::MAX_COPIED_BYTES_PER_TICK
                        && used + ChunkEncodeAhead::retainedBytes(false, false, copy, actors)
                                   > ChunkEncodeAhead::MAX_COPIED_BYTES_PER_TICK,
                "block actors past the cap are not caught before the chunk is kept");
    }

    using Plan = ChunkEncodeAhead;

    struct IntHasher {
        size_t operator()(int value) const {
            return std::hash<int>()(value);
        }
    };

    // players' next sends as keys: player p asks for first + p * step + i
    std::vector<std::vector<int>> picksOf(int players, int each, int step) {
        std::vector<std::vector<int>> picks(players);
        for (int p = 0; p < players; ++p)
            for (int i = 0; i < each; ++i)
                picks[p].push_back(p * step + i);
        return picks;
    }

    // a warm cache, no block actors: every stamp is a hit that keeps nothing and makes no job; the stamps (and the
    // storage reads they can make) still stop at the cap
    void cachedChunksWithoutBlockActorsAreBounded() {
        const auto picks = picksOf(50, 200, 1000);
        size_t stamps = 0, kept = 0;
        const Plan::PlanCounts counts = Plan::plan<int, IntHasher>(
                picks,
                [&](int) {
                    ++stamps;
                    return std::optional<Plan::Visit>(Plan::Visit{true, 0});
                },
                [&](int, const Plan::Visit &) { ++kept; });
        require(stamps == Plan::MAX_CHUNKS_PER_TICK, "cache hits were stamped past the cap: " + std::to_string(stamps));
        require(kept == Plan::MAX_CHUNKS_PER_TICK && counts.mChunks == Plan::MAX_CHUNKS_PER_TICK,
                "cache hits were kept past the cap: " + std::to_string(kept));
        require(counts.mJobs == 0 && counts.mBytes == 0, "cache hits made jobs or kept bytes");
    }

    // players next to each other ask for the same chunks: each is stamped once, hit or miss
    void sharedChunksAreStampedOnce() {
        const auto picks = picksOf(20, 100, 0); // all 20 players ask for keys 0..99
        std::vector<int> stamped(100, 0);
        for (bool cached: {true, false}) {
            std::fill(stamped.begin(), stamped.end(), 0);
            const Plan::PlanCounts counts = Plan::plan<int, IntHasher>(
                    picks,
                    [&](int key) {
                        ++stamped[key];
                        return std::optional<Plan::Visit>(Plan::Visit{cached, cached ? 0u : 100u});
                    },
                    [](int, const Plan::Visit &) {});
            for (int key = 0; key < 100; ++key)
                require(stamped[key] == 1, std::string(cached ? "a cache hit" : "a miss") + " was stamped "
                                                   + std::to_string(stamped[key]) + " times");
            require(counts.mChunks == 100 && counts.mJobs == (cached ? 0u : 100u), "shared chunks miscounted");
        }
    }

    // misses stop at the chunk cap; the round order gives every player their nearest chunks first
    void missesStopAtTheCapRoundByRound() {
        const auto picks = picksOf(4, 500, 1000);
        std::vector<int> keptOf(4, 0);
        const Plan::PlanCounts counts = Plan::plan<int, IntHasher>(
                picks, [](int) { return std::optional<Plan::Visit>(Plan::Visit{false, 1000}); },
                [&](int key, const Plan::Visit &) { ++keptOf[key / 1000]; });
        require(counts.mJobs == Plan::MAX_CHUNKS_PER_TICK, "misses past the cap became jobs");
        for (int p = 0; p < 4; ++p)
            require(keptOf[p] == (int) Plan::MAX_CHUNKS_PER_TICK / 4, "player " + std::to_string(p) + " got "
                                                                          + std::to_string(keptOf[p]) + " chunks");
    }

    // chunks that are not loaded take no stamp and leave the cap to the ones that are
    void unloadedChunksTakeNoStamp() {
        const auto picks = picksOf(1, 1000, 0);
        const Plan::PlanCounts counts = Plan::plan<int, IntHasher>(
                picks,
                [](int key) {
                    if (key % 2 == 0)
                        return std::optional<Plan::Visit>();
                    return std::optional<Plan::Visit>(Plan::Visit{true, 0});
                },
                [](int key, const Plan::Visit &) { require(key % 2 == 1, "an unloaded chunk was kept"); });
        require(counts.mChunks == Plan::MAX_CHUNKS_PER_TICK, "unloaded chunks used up the cap");
    }

    // the byte cap stops the batch before the chunk that would pass it is kept
    void bytesStopBeforeTheChunkThatPassesTheCap() {
        const auto picks = picksOf(1, 100, 0);
        const size_t each = Plan::MAX_COPIED_BYTES_PER_TICK / 10 + 1;
        size_t kept = 0;
        const Plan::PlanCounts counts = Plan::plan<int, IntHasher>(
                picks, [&](int) { return std::optional<Plan::Visit>(Plan::Visit{false, each}); },
                [&](int, const Plan::Visit &) { ++kept; });
        require(kept == 9 && counts.mBytes == 9 * each && counts.mBytes <= Plan::MAX_COPIED_BYTES_PER_TICK,
                "the byte cap kept " + std::to_string(kept) + " chunks");
    }

    // the heights the client lights a chunk from: above leaves, above water or its bed, through grass
    void skyHeights() {
        LevelChunk chunk(0, 0);
        const auto height = [](const std::vector<int32_t> &heights, int x, int z) {
            return heights[(size_t) ((z << 4) | x)];
        };
        require(height(chunk.getSkyHeights().mLight, 0, 0) == LevelChunk::MIN_Y, "an empty column holds the sky light");

        chunk.fillBlockLayer(64, BlockState("minecraft:stone"));
        chunk.setBlock(1, 70, 1, BlockState("minecraft:oak_leaves"));
        chunk.setBlock(2, 65, 2, BlockState("minecraft:water"));
        chunk.setBlock(3, 65, 3, BlockState("minecraft:short_grass"));
        const LevelChunkSkyHeights &heights = chunk.getSkyHeights();
        require(height(heights.mLight, 0, 0) == 65 && height(heights.mRender, 0, 0) == 65, "wrong height over stone");
        require(height(heights.mLight, 1, 1) == 71 && height(heights.mRender, 1, 1) == 71, "wrong height over leaves");
        require(height(heights.mLight, 2, 2) == 66 && height(heights.mRender, 2, 2) == 65, "wrong heights over water");
        require(height(heights.mLight, 3, 3) == 65, "grass holds the sky light");
    }

    void emptyChunk() {
        LevelChunk chunk(3, -7);
        require(chunk.snapshotNetwork().encode(nullptr) == encodedOnMain(chunk, nullptr),
                "an empty chunk encodes differently from its copy");
    }

    void bulkLayersMatchIndividualWrites() {
        LevelChunk bulk(3, -7);
        LevelChunk reference(3, -7);
        const BlockState dirt("minecraft:dirt");
        const BlockState grass("minecraft:grass_block");
        const int32_t dirtY = LevelChunk::MIN_Y + 15;
        const int32_t grassY = dirtY + 1;

        for (LevelChunk *chunk: {&bulk, &reference}) {
            chunk->setBlock(8, dirtY - 1, 4, grass);
            encodedOnMain(*chunk, nullptr);
        }

        bulk.fillBlockLayer(dirtY, dirt);
        std::vector<ChunkWrite> writes;
        bulk.setWriteLog(&writes);
        bulk.fillBlockLayer(grassY, grass);
        bulk.setWriteLog(nullptr);
        for (int x = 0; x < 16; ++x) {
            for (int z = 0; z < 16; ++z) {
                reference.setBlock(x, dirtY, z, dirt);
                reference.setBlock(x, grassY, z, grass);
            }
        }

        require(writes.size() == 256 && writes.front().mAfter->mName == grass.mName,
                "the bulk write lost the per-block write log");
        require(bulk.getNetworkSubChunkCount() == reference.getNetworkSubChunkCount(), "the layer changed section count");
        require(encodedOnMain(bulk, nullptr) == encodedOnMain(reference, nullptr),
                "the layer diverged from individual block writes");
    }

    void sectionsMatch() {
        const std::shared_ptr<BlockNetworkIdMap> map = translation();
        uint32_t seed = 1;
        for (const Shape &shape: shapes()) {
            LevelChunk chunk(5, 9);
            fill(chunk, shape, seed++);
            const LevelChunkNetworkSnapshot snapshot = chunk.snapshotNetwork();
            require(snapshot.encode(nullptr) == encodedOnMain(chunk, nullptr),
                    "copy differs from the chunk with " + std::to_string(shape.mDistinctStates) + " states");
            require(snapshot.encode(map.get()) == encodedOnMain(chunk, map.get()),
                    "translated copy differs with " + std::to_string(shape.mDistinctStates) + " states");
            require(snapshot.mSections.size() == (size_t) chunk.getNetworkSubChunkCount(),
                    "the copy holds another section count than the packet header");
        }
    }

    void sharedSections() {
        BlockDefinitionRegistry blocks;
        ItemDefinitionRegistry items;
        PacketCodecContext context(blocks, items);
        ChunkPacketCache cache;
        LevelChunk chunk(3, -2);
        const int index = 4 - LevelChunk::LOWEST_SUB_CHUNK_Y;
        const BlockState stone("minecraft:stone");
        chunk.fillBlockLayer(64, stone);
        chunk.setBlock(0, 65, 0, BlockState("minecraft:water"));
        const std::string actors("a\0b", 3);
        const auto first = cache.getSection(chunk, index, context, actors, 1);
        require(cache.getSection(chunk, index, context, actors, 2) == first, "another viewer rebuilt the section");

        SubChunkPacket expected;
        expected.mCenterPosition = Vector3i(2, 4, -2);
        SubChunkData &ground = expected.mSubChunks.emplace_back();
        ground.mPosition = Vector3i(1, 0, 0);
        ground.mResult = SubChunkRequestResult::Success;
        ground.mHasData = true;
        ground.mData = chunk.encodeSubChunkNetwork(index) + actors;
        ground.mHeightMapType = ground.mRenderHeightMapType = HeightMapDataType::HasData;
        ground.mHeightMapData.assign(256, 1);
        ground.mHeightMapData[0] = 2;
        ground.mRenderHeightMapData.assign(256, 1);
        SubChunkData &air = expected.mSubChunks.emplace_back();
        air.mPosition = Vector3i(1, 1, 0);
        air.mResult = SubChunkRequestResult::SuccessAllAir;
        air.mHeightMapType = air.mRenderHeightMapType = HeightMapDataType::TooLow;
        BinaryStream bytes;
        expected.writeWithHeader(bytes, context);

        std::vector<ChunkPacketCache::RequestedSection> entries{
                {Vector3i(1, 0, 0), first}, {air.mPosition, cache.getSection(chunk, index + 1, context, {}, 2)}};
        const auto packet = cache.getResponse(context, 0, expected.mCenterPosition, entries, 2);
        require(packet->getPacket() == bytes.getBuffer(), "shared section bytes differ from an uncached packet");
        require(cache.getResponse(context, 0, expected.mCenterPosition, entries, 3) == packet,
                "identical requests did not share compression");
        require(cache.getResponse(context, 0, Vector3i(), entries, 3) != packet, "another center reused a response");
        std::reverse(entries.begin(), entries.end());
        require(cache.getResponse(context, 0, expected.mCenterPosition, entries, 3) != packet,
                "reordered offsets reused a response");
        std::reverse(entries.begin(), entries.end());

        PacketCodecContext older(blocks, items, ProtocolCodecRegistry::instance().find(2169));
        BinaryStream flat;
        expected.writeWithHeader(flat, older);
        const std::vector<ChunkPacketCache::RequestedSection> oldEntries{
                {Vector3i(1, 0, 0), cache.getSection(chunk, index, older, actors, 3)},
                {air.mPosition, cache.getSection(chunk, index + 1, older, {}, 3)}};
        const auto oldPacket = cache.getResponse(older, 0, expected.mCenterPosition, oldEntries, 3);
        require(oldPacket->getPacket() == flat.getBuffer() && flat.getBuffer() != bytes.getBuffer(),
                "older protocol received counted height rows");

        entries[0].mSection = cache.getSection(chunk, index, context, "xyz", 3);
        const std::string changed = chunk.encodeSubChunkNetwork(index) + "xyz";
        require(entries[0].mSection != first && entries[0].mSection->mData.mData == changed,
                "a same-length actor edit was lost");
        require(cache.getResponse(context, 0, expected.mCenterPosition, entries, 3) != packet,
                "a response survived an actor edit");

        ChunkStreamHandler::writeChunkAnchorPacket(chunk, 0, context);
        chunk.setBlock(1, 70, 0, stone);
        const auto edited = cache.getSection(chunk, index, context, "xyz", 4);
        require(edited != entries[0].mSection && edited->mData.mHeightMapData.size() == 256
                        && edited->mData.mHeightMapData[1] == 7
                        && edited->mData.mData == chunk.encodeSubChunkNetwork(index) + "xyz",
                "an edit after the anchor did not reach the section");
        const LevelChunk reloaded(chunk);
        require(cache.getSection(reloaded, index, context, "xyz", 4) != edited, "reloaded chunk reused a section");
        PacketCodecContext other(blocks, items);
        require(cache.getSection(chunk, index, other, "xyz", 4) != edited, "codec contexts shared sections");
        auto ids = std::make_shared<BlockNetworkIdMap>();
        ids->add(stone.getHash(), BlockState("minecraft:dirt").getHash());
        context.setBlockNetworkIds(ids);
        const auto translated = cache.getSection(chunk, index, context, "xyz", 5);
        require(translated != edited && translated->mData.mData == chunk.encodeSubChunkNetwork(index, *ids) + "xyz"
                        && translated->mData.mData != edited->mData.mData,
                "a replacement block ID map reused a section");

        const std::string anchor = chunk.encodeNetworkAnchor();
        chunk.setBlock(0, 80, 0, 1, BlockState("minecraft:water"));
        require(chunk.encodeNetworkAnchor() != anchor, "a new highest layer kept the old anchor biomes");
        const auto water = cache.getSection(chunk, index + 1, context, {}, 6);
        require(water->mData.mResult == SubChunkRequestResult::Success, "a new layer was still sent as air");
    }

    void sectionCacheLimits() {
        BlockDefinitionRegistry blocks;
        ItemDefinitionRegistry items;
        PacketCodecContext context(blocks, items);
        ChunkPacketCache cache;
        const std::string actors(1024 * 1024, 'x');
        const int index = 4 - LevelChunk::LOWEST_SUB_CHUNK_Y;
        bool skippedSection = false;
        bool skippedResponse = false;
        for (int x = 0; x < 34; ++x) {
            LevelChunk chunk(x, 0);
            chunk.setBlock(0, 64, 0, BlockState("minecraft:stone"));
            const auto section = cache.getSection(chunk, index, context, actors, 1);
            const std::vector<ChunkPacketCache::RequestedSection> entries{{Vector3i(), section}};
            const auto packet = cache.getResponse(context, 0, Vector3i(x, 4, 0), entries, 1);
            require(packet->getPacketSize() > actors.size(), "a cache limit truncated the response");
            skippedSection |= section->mSerial == 0;
            skippedResponse |= section->mSerial != 0
                               && cache.getResponse(context, 0, Vector3i(x, 4, 0), entries, 1) != packet;
            require(cache.sectionBytes() <= ChunkPacketCache::MAX_SECTION_BYTES
                            && cache.responseBytes() <= ChunkPacketCache::MAX_RESPONSE_BYTES,
                    "section cache exceeded its budget");
        }
        require(skippedSection && skippedResponse, "the test never reached both cache limits");
        cache.expire(ChunkPacketCache::EXPIRY_TICKS + 2);
        require(cache.sectionBytes() == 0 && cache.responseBytes() == 0, "expired section data stayed resident");
    }

    void packetsMatch() {
        BlockDefinitionRegistry blocks;
        ItemDefinitionRegistry items;
        PacketCodecContext current(blocks, items);
        PacketCodecContext older(blocks, items);
        older.setBlockNetworkIds(translation());
        const std::string blockActors("\x0a\x00\x00\x03\x01\x02\x03", 7);

        uint32_t seed = 100;
        for (const PacketCodecContext *context: {&current, &older}) {
            for (const Shape &shape: shapes()) {
                LevelChunk chunk(-12, 31);
                fill(chunk, shape, seed++);
                ChunkPacketCache::Stamp stamp;
                stamp.mBlockActors = blockActors;
                const ChunkEncodeAhead::Job job{ChunkPacketCache::Key{nullptr, 0, context}, stamp, *context,
                                                chunk.snapshotNetwork(), -12, 31, 1, std::string()};

                const uint32_t subChunks = (uint32_t) chunk.getNetworkSubChunkCount();
                const std::string onMain = ChunkStreamHandler::writeChunkPacket(
                        -12, 31, 1, subChunks, encodedOnMain(chunk, context->getBlockNetworkIds()) + blockActors,
                        *context);
                require(ChunkEncodeAhead::encode(job) == onMain,
                        "a worker's packet differs from the main thread's with "
                                + std::to_string(shape.mDistinctStates) + " states");
            }
        }
    }

    // workers read only their copies: the main thread editing the chunks meanwhile changes no packet
    void copiesAreImmutable() {
        BlockDefinitionRegistry blocks;
        ItemDefinitionRegistry items;
        PacketCodecContext context(blocks, items);

        std::vector<LevelChunk> chunks;
        std::vector<ChunkEncodeAhead::Job> jobs;
        std::vector<std::string> expected;
        const std::vector<Shape> all = shapes();
        for (size_t i = 0; i < 64; ++i) {
            chunks.emplace_back((int32_t) i, 0);
            fill(chunks.back(), all[i % all.size()], (uint32_t) (1000 + i));
        }
        for (size_t i = 0; i < chunks.size(); ++i) {
            ChunkPacketCache::Stamp stamp;
            jobs.push_back(ChunkEncodeAhead::Job{ChunkPacketCache::Key{nullptr, (int64_t) i, &context}, stamp,
                                                 context, chunks[i].snapshotNetwork(), (int32_t) i, 0, 0,
                                                 std::string()});
            expected.push_back(ChunkEncodeAhead::encode(jobs.back()));
        }

        std::atomic<size_t> next{0};
        std::vector<std::thread> workers;
        for (int t = 0; t < 4; ++t) {
            workers.emplace_back([&]() {
                for (size_t index = next++; index < jobs.size(); index = next++)
                    jobs[index].mEncoded = ChunkEncodeAhead::encode(jobs[index]);
            });
        }
        std::mt19937 random(7);
        const std::vector<BlockState> &pool = states();
        for (int edit = 0; edit < 20000; ++edit) {
            LevelChunk &chunk = chunks[random() % chunks.size()];
            chunk.setBlock((int) (random() % 16), (int32_t) (random() % 384) - 64, (int) (random() % 16),
                           pool[random() % pool.size()]);
        }
        for (std::thread &worker: workers)
            worker.join();

        for (size_t i = 0; i < jobs.size(); ++i)
            require(jobs[i].mEncoded == expected[i], "an encoding changed with its source chunk");
    }
}

int main() {
    BedrockLog::addEndPoint(std::make_shared<ContentLogEndPoint>(false));
    BlockPaletteRegistry::getInstance().initialize();

    int failures = 0;
    const auto check = [&failures](const char *name, const std::function<void()> &run) {
        try {
            run();
            LOG_INFO(LogAreaID::Server, "PASS: %s", name);
        } catch (const std::exception &error) {
            ++failures;
            LOG_ERROR(LogAreaID::Server, "FAIL: %s: %s", name, error.what());
        }
    };

    check("the sky lights a column down to what holds its light", skyHeights);
    check("empty chunk copy encodes like the chunk", emptyChunk);
    check("bulk layers match individual block writes", bulkLayersMatchIndividualWrites);
    check("copy size is known before the copy", copySizeKnownBeforeCopy);
    check("the batch cap counts block actors before keeping them", retainedBytesCountBlockActors);
    check("chunk copy encodes like the chunk, every palette width", sectionsMatch);
    check("section packets share only matching data", sharedSections);
    check("section and response storage is bounded", sectionCacheLimits);
    check("worker packet equals the main thread packet", packetsMatch);
    check("copies stay the same while the chunks change", copiesAreImmutable);
    check("cached chunks without block actors stop at the chunk cap", cachedChunksWithoutBlockActorsAreBounded);
    check("chunks several players ask for are stamped once", sharedChunksAreStampedOnce);
    check("misses stop at the chunk cap, round by round", missesStopAtTheCapRoundByRound);
    check("chunks not loaded take no stamp", unloadedChunksTakeNoStamp);
    check("the byte cap stops before the chunk that passes it", bytesStopBeforeTheChunkThatPassesTheCap);

    BedrockLog::flush();
    return failures == 0 ? 0 : 1;
}
