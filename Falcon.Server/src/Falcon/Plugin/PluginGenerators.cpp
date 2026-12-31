#include "Falcon/Plugin/PluginGenerators.h"

#include "Core/Debug/BedrockLog.h"
#include "Falcon/Plugin/LoadedPlugin.h"
#include "Falcon/Plugin/PluginApiGuard.h"
#include "Falcon/Plugin/PluginApiHelpers.h"
#include "Protocol/BlockStateHasher.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/LevelGen/Biome/BiomeChunkGenDataRegistry.h"
#include "World/Level/LevelGen/ChunkGenerator.h"
#include "World/Level/LevelGen/GeneratorRegistry.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <utility>

namespace {
    constexpr size_t MAX_NAME_LENGTH = 64;
    constexpr size_t COLUMNS = 256;
    constexpr uint32_t HEIGHT = LevelChunk::MAX_Y - LevelChunk::MIN_Y + 1;
    const char *const DEFAULT_BIOME = "minecraft:plains";

    // as long as a stopping plugin's asynchronous task gets
    constexpr std::chrono::seconds CLOSE_WAIT{10};
    // a broken generator is asked again now and then, not for every chunk of every tick
    constexpr std::chrono::seconds RETRY_DELAY{1};

    bool isValidName(const std::string &name) {
        return !name.empty() && name.size() <= MAX_NAME_LENGTH
               && std::all_of(name.begin(), name.end(), [](char character) {
                      return (character >= 'a' && character <= 'z') || (character >= '0' && character <= '9')
                             || character == '_' || character == '-' || character == '.' || character == ':';
                  });
    }
}

// outlives the plugin with the worlds that use it: closed, it only refuses
class PluginGeneratorSource {
public:
    PluginGeneratorSource(LoadedPlugin &plugin, const FalconGeneratorDescriptor &descriptor,
                          std::vector<const BlockState *> blocks, std::vector<uint32_t> biomes)
            : mPlugin(&plugin), mPluginName(plugin.mDescription.mName), mName(descriptor.name),
              mHandler(descriptor.handler), mUserData(descriptor.userData), mBlocks(std::move(blocks)),
              mBiomes(std::move(biomes)) {}

    // false when the handler cannot be called, throws, gives up or answers out of its palettes
    bool run(const FalconChunkRequest &request, std::vector<uint16_t> &blocks, std::array<uint8_t, COLUMNS> &biomes) {
        {
            std::lock_guard<std::mutex> lock(mMutex);
            if (mClosed || std::chrono::steady_clock::now() < mRetryAt)
                return false;
            mRunning++;
        }

        const char *failure = _call(request, blocks, biomes);

        std::lock_guard<std::mutex> lock(mMutex);
        if (failure != nullptr) {
            mRetryAt = std::chrono::steady_clock::now() + RETRY_DELAY;
            // 1, 2, 4...: a broken generator would flood the log
            ++mFailures;
            if ((mFailures & (mFailures - 1)) == 0)
                LOG_ERROR(LogAreaID::Server, "[%s] The generator %s did not make chunk %d, %d: %s (%llu so far)",
                          mPluginName.c_str(), mName.c_str(), request.chunkX, request.chunkZ, failure,
                          (unsigned long long) mFailures);
        }
        // under the lock: close() may return, and the plugin go, right after it
        if (--mRunning == 0)
            mIdle.notify_all();
        return failure == nullptr;
    }

    void refuse() {
        std::lock_guard<std::mutex> lock(mMutex);
        mClosed = true;
    }

    bool awaitIdle(std::chrono::steady_clock::time_point deadline) {
        std::unique_lock<std::mutex> lock(mMutex);
        if (mIdle.wait_until(lock, deadline, [this] { return mRunning == 0; }))
            return true;
        LOG_ERROR(LogAreaID::Server, "[%s] The generator %s is still making a chunk after %lld seconds",
                  mPluginName.c_str(), mName.c_str(), (long long) CLOSE_WAIT.count());
        return false;
    }

    const std::vector<const BlockState *> &getBlocks() const {
        return mBlocks;
    }

    const std::vector<uint32_t> &getBiomes() const {
        return mBiomes;
    }

private:
    const char *_call(const FalconChunkRequest &request, std::vector<uint16_t> &blocks,
                      std::array<uint8_t, COLUMNS> &biomes) {
        try {
            blocks.assign(COLUMNS * HEIGHT, 0);
            const PluginApiGuard::CallScope scope(mPlugin);
            // on the main thread too: reading a level from there would ask for the chunk being made
            const PluginApiGuard::OffMainScope offMain;
            if (mHandler(&request, blocks.data(), biomes.data(), mUserData) == 0)
                return "it gave up";
        } catch (...) {
            return "it threw an exception";
        }
        if (*std::max_element(blocks.begin(), blocks.end()) >= mBlocks.size())
            return "it placed a block it did not register";
        if (*std::max_element(biomes.begin(), biomes.end()) >= mBiomes.size())
            return "it placed a biome it did not register";
        return nullptr;
    }

    LoadedPlugin *mPlugin;
    const std::string mPluginName;
    const std::string mName;
    const FalconChunkHandler mHandler;
    void *const mUserData;
    // interned, air first
    const std::vector<const BlockState *> mBlocks;
    const std::vector<uint32_t> mBiomes;

    std::mutex mMutex;
    std::condition_variable mIdle;
    size_t mRunning = 0;
    bool mClosed = false;
    uint64_t mFailures = 0;
    std::chrono::steady_clock::time_point mRetryAt;
};

namespace {
    class PluginChunkGenerator : public ChunkGenerator {
    public:
        PluginChunkGenerator(std::shared_ptr<PluginGeneratorSource> source, int64_t seed)
                : mSource(std::move(source)), mSeed(seed), mAirHash(BlockStateHasher::hash("minecraft:air")) {}

        DimensionType getDimensionType() const override {
            return DimensionType::Overworld;
        }

        void generate(LevelChunk &chunk) const override {
            tryGenerate(chunk);
        }

        bool tryGenerate(LevelChunk &chunk) const override {
            // 192 KB a chunk, kept by the thread
            thread_local std::vector<uint16_t> blocks;
            std::array<uint8_t, COLUMNS> biomes{};
            const FalconChunkRequest request{mSeed, chunk.getX(), chunk.getZ(), LevelChunk::MIN_Y, HEIGHT};
            if (!mSource->run(request, blocks, biomes))
                return false;

            LevelChunk made(chunk.getX(), chunk.getZ());
            made.setDimension(DimensionType::Overworld);
            _placeBiomes(made, biomes);
            _placeBlocks(made, blocks);
            _keepBlocks(made, chunk);
            made.setPopulated(true);
            made.clearDirty();
            chunk = std::move(made);
            return true;
        }

        bool canFail() const override {
            return true;
        }

        bool hasDecoration() const override {
            return false;
        }

        void decorate(Level &, LevelChunk &, std::vector<GeneratedBlockChange> *) const override {}

        int64_t getSeed() const override {
            return mSeed;
        }

        int getSpawnY() const override {
            return 64;
        }

        int32_t getAirHash() const override {
            return mAirHash;
        }

        int32_t pickBiome(int32_t, int32_t, int32_t) const override {
            return (int32_t) mSource->getBiomes().front();
        }

    private:
        void _placeBiomes(LevelChunk &chunk, const std::array<uint8_t, COLUMNS> &columns) const {
            const std::vector<uint32_t> &palette = mSource->getBiomes();
            chunk.setBiome(palette[columns[0]]);
            if (std::all_of(columns.begin(), columns.end(), [&](uint8_t biome) { return biome == columns[0]; }))
                return;

            std::array<uint32_t, SubChunk::BLOCK_COUNT> section;
            for (size_t position = 0; position < section.size(); ++position)
                section[position] = palette[columns[position >> 4]];
            for (int index = 0; index < LevelChunk::SUB_CHUNK_COUNT; ++index)
                chunk.setGeneratedBiomes(index, section);
        }

        void _placeBlocks(LevelChunk &chunk, const std::vector<uint16_t> &blocks) const {
            const std::vector<const BlockState *> &palette = mSource->getBlocks();
            std::array<const BlockState *, SubChunk::BLOCK_COUNT> section;
            for (int index = 0; index < LevelChunk::SUB_CHUNK_COUNT; ++index) {
                bool empty = true;
                for (size_t column = 0; column < COLUMNS; ++column) {
                    const uint16_t *from = blocks.data() + column * HEIGHT + (size_t) index * 16;
                    for (size_t y = 0; y < 16; ++y) {
                        empty = empty && from[y] == 0;
                        section[column << 4 | y] = palette[from[y]];
                    }
                }
                if (!empty)
                    chunk.getSubChunk(index).setGeneratedBlocks(section);
            }
        }

        // a chunk whose terrain failed is resident without any: its blocks were all placed since
        void _keepBlocks(LevelChunk &made, const LevelChunk &chunk) const {
            for (int index = 0; index < LevelChunk::SUB_CHUNK_COUNT; ++index) {
                const SubChunk &section = chunk.getSubChunk(index);
                if (section.isEmpty())
                    continue;

                for (int position = 0; position < SubChunk::BLOCK_COUNT; ++position) {
                    const int x = position >> 8;
                    const int z = position >> 4 & 15;
                    const int y = position & 15;
                    for (int layer = 0; layer < 2; ++layer) {
                        const BlockState &state = section.getBlock(x, y, z, layer);
                        if (state.mName != BlockNames::AIR)
                            made.setBlock(x, LevelChunk::MIN_Y + index * 16 + y, z, layer, state);
                    }
                }
            }
        }

        std::shared_ptr<PluginGeneratorSource> mSource;
        int64_t mSeed;
        int32_t mAirHash;
    };

}

PluginGenerators &PluginGenerators::getInstance() {
    static PluginGenerators instance;
    return instance;
}

bool PluginGenerators::add(LoadedPlugin &plugin, const FalconGeneratorDescriptor &descriptor) {
    const std::string name = descriptor.name == nullptr ? std::string() : std::string(descriptor.name);
    const auto refuse = [&](const std::string &reason) {
        LOG_ERROR(LogAreaID::Server, "[%s] Could not register the generator %s: %s", plugin.mDescription.mName.c_str(),
                  name.c_str(), reason.c_str());
        return false;
    };
    if (plugin.mStopping || plugin.mStopped)
        return refuse("the plugin is stopping");
    if (descriptor.handler == nullptr)
        return refuse("it has no handler");
    if (!isValidName(name))
        return refuse("a name is 1 to 64 of a-z, 0-9, _, -, . and :");
    if (GeneratorRegistry::contains(name))
        return refuse("the name is taken");
    if (descriptor.blockCount > FALCON_GENERATOR_MAX_BLOCKS || descriptor.biomeCount > FALCON_GENERATOR_MAX_BIOMES
        || (descriptor.blockCount != 0 && descriptor.blocks == nullptr)
        || (descriptor.biomeCount != 0 && descriptor.biomes == nullptr))
        return refuse("its blocks or biomes are missing or too many");

    std::vector<const BlockState *> blocks{SubChunk::intern(BlockState())};
    for (uint32_t index = 0; index < descriptor.blockCount; ++index) {
        const FalconGeneratorBlock &block = descriptor.blocks[index];
        BlockState state;
        if (block.name == nullptr || !PluginApiHelpers::resolveBlock(block.name, block.statesJson, state))
            return refuse(std::string("unknown block ") + (block.name == nullptr ? "" : block.name)
                          + (block.statesJson == nullptr ? "" : std::string(" ") + block.statesJson));
        blocks.push_back(SubChunk::intern(state));
    }
    // cached in the state on first use: not by several chunk threads at once
    for (const BlockState *state: blocks)
        state->getHash();

    BiomeChunkGenDataRegistry::initialize();
    std::vector<uint32_t> biomes;
    for (uint32_t index = 0; index < std::max(descriptor.biomeCount, 1u); ++index) {
        const char *biome = descriptor.biomeCount == 0 ? DEFAULT_BIOME : descriptor.biomes[index];
        const int32_t id = biome == nullptr ? -1 : BiomeChunkGenDataRegistry::getBiomeId(biome);
        if (id < 0)
            return refuse(std::string("unknown biome ") + (biome == nullptr ? "" : biome));
        biomes.push_back((uint32_t) id);
    }

    const auto source = std::make_shared<PluginGeneratorSource>(plugin, descriptor, std::move(blocks),
                                                                std::move(biomes));
    GeneratorRegistry::add(name, [source](DimensionType, int64_t seed, DimensionFactory::GeneratorType,
                                          const std::string &) -> std::unique_ptr<ChunkGenerator> {
        return std::make_unique<PluginChunkGenerator>(source, seed);
    }, &plugin);
    mSources[&plugin].push_back(source);
    return true;
}

bool PluginGenerators::close(LoadedPlugin &plugin) {
    const auto found = mSources.find(&plugin);
    if (found == mSources.end())
        return true;

    GeneratorRegistry::forget(&plugin);
    for (const auto &source: found->second)
        source->refuse();
    const auto deadline = std::chrono::steady_clock::now() + CLOSE_WAIT;
    bool idle = true;
    for (const auto &source: found->second)
        idle = source->awaitIdle(deadline) && idle;
    return idle;
}

void PluginGenerators::removePlugin(LoadedPlugin &plugin) {
    mSources.erase(&plugin);
}
