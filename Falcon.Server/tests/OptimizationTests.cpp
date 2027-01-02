#include "Server/ServerHost.h"
#include "Falcon/Plugin/PluginTransactions.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Level/Storage/PlayerDataProvider.h"
#include "World/Level/Storage/SaveJournal.h"
#include "SaveJournalProbe.h"
#include "World/Actor/ActorAttributes.h"
#include "Server/ServerPaths.h"
#include "Network/ServerNetworkHandler.h"
#include "Network/Handler/ChunkStreamHandler.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Server/Commands/KillCommand.h"
#include "Server/Commands/ServerCommandOrigin.h"
#include "Server/Commands/ExecuteCommandOrigin.h"
#include "Server/Commands/CommandMap.h"
#include "Core/Event/EventBus.h"
#include "Core/Debug/BedrockLog.h"
#include "Core/Debug/ContentLogEndPoint.h"
#include "Protocol/Packets/CommandRequestPacket.h"
#include "Protocol/Packets/SetActorMotionPacket.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/ServerActor.h"
#include "World/Level/Block/BlockLightProperties.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Block/Systems/RedstoneSystem.h"
#include "World/Level/BlockTickingQueue.h"
#include "World/Level/Chunk/SubChunk.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Chunk/LightStorage.h"
#include "Core/Utility/BinaryDataException.h"
#include "World/Level/Storage/SaveJournal.h"
#include "Core/Utility/BinaryStream.h"
#include "Core/Utility/ReadOnlyBinaryStream.h"
#include "World/Level/LevelGen/DimensionFactory.h"
#include "World/Level/LevelGen/GeneratorChunkSource.h"
#include "World/Level/LightSystem.h"
#include "World/Level/TickingAreaManager.h"
#include "World/Level/WorldManager.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <deque>
#include <filesystem>
#include <functional>
#include <mutex>
#include <random>
#include <stdexcept>
#include <thread>
#include <vector>

class LevelPersistenceProbe {
public:
    static void useFlatGenerator(Level &level) {
        level.mGenerator = DimensionFactory::createGenerator(DimensionType::Overworld, level.getSeed(),
                                                            DimensionFactory::GeneratorType::Flat);
    }

    static bool savedBlock(Level &level, int32_t x, int32_t y, int32_t z, const std::string &name) {
        LevelChunk chunk(x >> 4, z >> 4);
        return level.mStorage.loadChunk(chunk) && chunk.getBlock(x & 15, y, z & 15).mName == name;
    }

    static bool storesEntity(Level &level, int64_t uniqueId) {
        return level.mStorage.hasEntity(uniqueId);
    }

    static bool hasPendingSave(Level &level, int32_t x, int32_t z) {
        return level.mChunkWorker->hasPendingSave(x, z);
    }

    static bool failSave(Level &level) {
        level.mChunkWorker->waitForSaves();
        level.mStorage.close();
        level.mChunkWorker->requestSave(std::make_unique<LevelChunk>(level.getChunk(0, 0)));
        const bool failed = !level.mChunkWorker->waitForSaves();
        if (!level.mStorage.open(WorldManager::getWorldsDirectory(), level.getName(), level.getDimensionId()))
            throw std::runtime_error("Could not reopen fixture storage");
        return failed;
    }

    static void queueOverflow(Level &level, int count = 2048, bool invalidY = false) {
        for (int i = 0; i < count; ++i) {
            GeneratedBlockChange change;
            change.mX = i % 16;
            change.mZ = (i / 16) % 16;
            change.mY = invalidY ? LevelChunk::MIN_Y - 1 : 140 + i / 256;
            change.mState = SubChunk::intern(BlockState("minecraft:diamond_block"));
            level.mIncomingChanges.push_back(std::move(change));
        }
    }

    static void storeGenerated(Level &level, ChunkLoadResult &result) {
        level._storeGeneratedContent(result);
    }

    static void stagePending(Level &level, int32_t x, int32_t z, int count,
                             const char *block = "minecraft:diamond_block") {
        auto &changes = level.mPendingBlockChanges[Level::_packChunk(x, z)];
        for (int i = 0; i < count; ++i) {
            GeneratedBlockChange change;
            change.mX = x * 16 + i % 16;
            change.mZ = z * 16 + (i / 16) % 16;
            change.mY = 140 + (i / 256) % 64;
            change.mState = SubChunk::intern(BlockState(block));
            changes.push_back(std::move(change));
        }
        level.mPendingBlockChangeCount += count;
    }

    static bool writing(Level &level) {
        return level.mPendingChangeWrite.valid();
    }

    static void holdWrite(Level &level, int32_t x, int32_t z,
                          std::promise<std::vector<GeneratedBlockChange>> &completion) {
        level.mPersistingChangeKeys.insert(Level::_packChunk(x, z));
        level.mPendingChangeWrite = completion.get_future();
    }

    static size_t outstanding(Level &level) {
        return level.mChunkWorker->getOutstandingGenerationCount();
    }

    static void finishWrites(Level &level) {
        level.mChunkWorker->waitForSaves();
        level._finishPendingChangeWrite(true);
    }

    static std::vector<GeneratedBlockChange> storedPending(Level &level, int32_t x, int32_t z) {
        return level.mStorage.loadPendingBlockChanges(x, z);
    }

    static void saveEmpty(Level &level, int32_t x, int32_t z) {
        LevelChunk chunk(x, z);
        chunk.setPopulated(true);
        if (!level.mStorage.saveChunk(chunk))
            throw std::runtime_error("Could not save pressure fixture chunk");
    }

    static void failPendingWrite(Level &level, int32_t x, int32_t z) {
        level.mChunkWorker->waitForSaves();
        const int64_t key = Level::_packChunk(x, z);
        auto &changes = level.mPendingBlockChanges.at(key);
        level.mPersistingChangeKeys.insert(key);
        level.mPersistingChangeCount = changes.size();
        level.mPendingBlockChangeCount -= changes.size();
        level.mStorage.close();
        level.mPendingChangeWrite = level.mChunkWorker->requestPersistChanges(x, z, std::move(changes));
        level.mPendingBlockChanges.erase(key);
        finishWrites(level);
        if (!level.mStorage.open(WorldManager::getWorldsDirectory(), level.getName(), level.getDimensionId()))
            throw std::runtime_error("Could not reopen pending-write fixture storage");
    }
};

// runs the queued main thread tasks: the tests have no server loop
class ServerTickProbe {
public:
    static void leave(ServerNetworkHandler &owner, const NetworkIdentifier &id) {
        owner.onConnectionClosed(id, DisconnectFailReason::Disconnected, "");
    }

    static void tickOverworld(ServerNetworkHandler &owner, World &world) {
        owner._tickOverworld(world);
    }

    static void tickDimension(ServerNetworkHandler &owner, World &world, Level &level) {
        owner._tickDimension(world, level);
    }

    static void runMainThreadTasks(ServerNetworkHandler &owner) {
        std::vector<std::function<void()>> tasks;
        {
            std::lock_guard<std::mutex> lock(owner.mMainThreadTaskMutex);
            tasks.swap(owner.mMainThreadTasks);
        }
        for (const std::function<void()> &task: tasks)
            task();
    }
};

namespace {
    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    // fails its first chunk, like a generator bug surfacing on a worker
    class TickProbe final : public BlockActor {
    public:
        const char *getBlockActorId() const override {
            return "TickProbe";
        }

        Tag saveNbt() const override {
            return {};
        }

        void loadNbt(const Tag &, const PacketCodecContext &) override {}

        bool tick(ServerNetworkHandler &) override {
            ++mTicks;
            if (mAction)
                mAction();
            return mKeep;
        }

        std::function<void()> mAction;
        int mTicks = 0;
        bool mKeep = true;
    };

    class ThrowOnceGenerator : public ChunkGenerator {
    public:
        DimensionType getDimensionType() const override {
            return DimensionType::Overworld;
        }

        void generate(LevelChunk &) const override {
            if (!mThrown) {
                mThrown = true;
                throw std::runtime_error("generation failed");
            }
        }

        void decorate(Level &, LevelChunk &, std::vector<GeneratedBlockChange> *) const override {}

        int64_t getSeed() const override {
            return 1;
        }

        int getSpawnY() const override {
            return 64;
        }

        int32_t getAirHash() const override {
            return 0;
        }

        int32_t pickBiome(int32_t, int32_t, int32_t) const override {
            return 0;
        }

    private:
        mutable bool mThrown = false;
    };
}

namespace {
    class FakePeer : public NetworkPeer {
    public:
        void sendPacket(const std::string &data, Reliability, Compressibility) override {
            mSentBytes += data.size();
        }

        DataStatus receivePacket(std::string &outData) override {
            std::lock_guard<std::mutex> lock(mMutex);
            if (mIncoming.empty())
                return DataStatus::NoData;
            outData = std::move(mIncoming.front());
            mIncoming.pop_front();
            return DataStatus::HasData;
        }

        NetworkStatus getNetworkStatus() const override {
            return NetworkStatus();
        }

        bool usesGamePacketId() const override {
            return false;
        }

        bool encryptsGamePackets() const override {
            return false;
        }

        // batched like a client does, behind the compression header once it is on
        void deliver(const std::string &packet, bool compressed = false) {
            std::string batch;
            if (compressed)
                batch.push_back((char) CompressedNetworkPeer::CompressionAlgorithm::None);
            batch.push_back((char) packet.size());
            batch += packet;
            std::lock_guard<std::mutex> lock(mMutex);
            mIncoming.push_back(batch);
        }

        std::atomic<size_t> mSentBytes{0};

    private:
        std::mutex mMutex;
        std::deque<std::string> mIncoming;
    };

    // answers the first packet at once, like a client on a fast link
    class AnsweringPeer : public FakePeer {
    public:
        explicit AnsweringPeer(std::string reply) : mReply(std::move(reply)) {}

        void sendPacket(const std::string &data, Reliability reliability, Compressibility compressibility) override {
            FakePeer::sendPacket(data, reliability, compressibility);
            if (mReply.empty())
                return;

            deliver(mReply, true);
            mReply.clear();
        }

    private:
        std::string mReply;
    };

    class FakeConnector : public Connector {
    public:
        bool host(const ConnectionDefinition &) override {
            return true;
        }

        void disconnect() override {}

        void runEvents() override {
            std::vector<std::pair<NetworkIdentifier, std::shared_ptr<NetworkPeer>>> joining;
            {
                std::lock_guard<std::mutex> lock(mMutex);
                joining.swap(mJoining);
            }
            for (const auto &entry: joining)
                mCallbacks->onNewIncomingConnection(entry.first, entry.second);
        }

        std::shared_ptr<NetworkPeer> getPeerForUser(const NetworkIdentifier &) override {
            return nullptr;
        }

        bool closeConnection(const NetworkIdentifier &id) override {
            std::lock_guard<std::mutex> lock(mMutex);
            mClosed.push_back(id);
            return true;
        }

        TransportLayer getNetworkType() const override {
            return TransportLayer::NetherNet;
        }

        bool isIPv4Supported() const override {
            return true;
        }

        bool isIPv6Supported() const override {
            return false;
        }

        void join(const NetworkIdentifier &id, std::shared_ptr<NetworkPeer> peer) {
            std::lock_guard<std::mutex> lock(mMutex);
            mJoining.emplace_back(id, std::move(peer));
        }

        size_t closedCount() {
            std::lock_guard<std::mutex> lock(mMutex);
            return mClosed.size();
        }

    private:
        std::mutex mMutex;
        std::vector<std::pair<NetworkIdentifier, std::shared_ptr<NetworkPeer>>> mJoining;
        std::vector<NetworkIdentifier> mClosed;
    };

    // splits every batch it is sent back into packets, in the order the connection got them
    class OrderPeer : public FakePeer {
    public:
        void sendPacket(const std::string &data, Reliability reliability, Compressibility compressibility) override {
            FakePeer::sendPacket(data, reliability, compressibility);
            std::lock_guard<std::mutex> lock(mPacketsMutex);
            size_t cursor = 0;
            while (cursor < data.size()) {
                uint32_t length = 0;
                for (unsigned shift = 0; cursor < data.size(); shift += 7) {
                    const auto byte = (unsigned char) data[cursor++];
                    length |= uint32_t(byte & 0x7f) << shift;
                    if ((byte & 0x80) == 0)
                        break;
                }
                mPackets.push_back(data.substr(cursor, length));
                cursor += length;
            }
        }

        std::vector<std::string> packets() {
            std::lock_guard<std::mutex> lock(mPacketsMutex);
            return mPackets;
        }

    private:
        std::mutex mPacketsMutex;
        std::vector<std::string> mPackets;
    };

    class RecordingListener : public NetworkHandler::Listener {
    public:
        void onNewIncomingConnection(const NetworkIdentifier &) override {
            mEvents.push_back("open");
        }

        void onConnectionClosed(const NetworkIdentifier &, DisconnectFailReason reason, const std::string &) override {
            mEvents.push_back(reason == DisconnectFailReason::ConnectionRefused ? "refused" : "closed");
        }

        void onDataReceived(const NetworkIdentifier &, const std::string &data) override {
            mEvents.push_back("data:" + data);
        }

        std::vector<std::string> mEvents;
    };

    template <typename Predicate>
    void pumpUntil(NetworkHandler &network, Predicate done, const char *message) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        while (!done()) {
            require(std::chrono::steady_clock::now() < deadline, message);
            network.runEvents();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
}

int main() {
    BedrockLog::addEndPoint(std::make_shared<ContentLogEndPoint>(false));
    const auto root = std::filesystem::temp_directory_path()
                      / ("falcon-optimization-"
                         + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const auto previousRoot = ServerPaths::getRoot();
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
    check("the health of an actor is the one found by name", []() {
        const std::string health = "minecraft:health";
        ActorAttributes attributes;
        require(attributes.getHealth() == 0.0f, "an actor without health has some");
        attributes.ensure("minecraft:movement", 0.0f, 1.0f, 0.5f);
        require(attributes.getHealth() == 0.0f, "another attribute passed for the health");
        attributes.ensure(health, 0.0f, 20.0f, 12.0f);
        attributes.ensure("minecraft:absorption", 0.0f, 4.0f, 3.0f);
        require(attributes.getHealth() == 12.0f, "a health added after another attribute is not found");

        const auto follows = [&](const ActorAttributes &read) { return read.getHealth() == read.get(health); };
        attributes.setClamped(health, 50.0f);
        require(attributes.getHealth() == 20.0f && follows(attributes), "a new health is not read");
        attributes.define(health, 0.0f, 8.0f, 8.0f, false);
        require(attributes.getHealth() == 8.0f && follows(attributes), "a defined health is not read");
        const ActorAttributes copy = attributes;
        attributes.set(health, 0.0f);
        require(attributes.getHealth() == 0.0f && copy.getHealth() == 8.0f, "a copy does not keep its own health");
        for (const ActorAttributes &defaults: {ActorAttributes::createActorDefaults(),
                                               ActorAttributes::createMobDefaults(),
                                               ActorAttributes::createPlayerDefaults()})
            require(defaults.getHealth() == 20.0f && follows(defaults), "a default health is not read");
    });
    check("random tick sections react to chunk edits", []() {
        LevelChunk chunk(0, 0);
        const BlockState leaves("minecraft:oak_leaves");
        const BlockState stone("minecraft:stone");
        const BlockState water("minecraft:water");
        const auto mayTick = [](const BlockState &state) { return state.mName == "minecraft:oak_leaves"; };
        const auto verify = [&](uint32_t nonEmpty, uint32_t eligible) {
            const auto sections = chunk.getRandomTickSections(mayTick);
            require(sections.mNonEmpty == nonEmpty && sections.mEligible == eligible,
                    "wrong random tick sections");
        };

        verify(0, 0);
        chunk.setBlock(0, LevelChunk::MIN_Y, 0, stone);
        verify(1u, 0);
        chunk.setBlock(0, LevelChunk::MIN_Y, 0, leaves);
        verify(1u, 1u);
        const LevelChunk &readOnly = chunk;
        const SubChunk &section = readOnly.getSubChunk(0);
        require(section.getPotentialRandomTickState(0, 0, 0) == &section.getBlock(0, 0, 0)
                        && section.getPotentialRandomTickState(1, 0, 0) == nullptr,
                "small palette did not filter the sampled entries");
        chunk.setBlock(0, LevelChunk::MIN_Y + 8, 0, leaves);
        verify(1u, 1u);
        require(section.getPotentialRandomTickState(0, 8, 0) == &section.getBlock(0, 8, 0),
                "reusing a palette entry did not enable random ticks at its new height");
        require(section.getRandomTickYMask() == (1u | 1u << 8), "the section did not track the heights that can tick");

        chunk.setBlock(0, LevelChunk::MIN_Y + 16, 0, 1, water);
        chunk.setBlock(0, LevelChunk::MIN_Y + 16, 0, 1, leaves);
        verify(3u, 1u);
        chunk.getSubChunk(2).setBlock(0, 0, 0, leaves);
        verify(7u, 5u);
        chunk.pack();
        verify(7u, 5u);

        for (int i = 0; i < 65; ++i)
            chunk.setBlock(i & 15, LevelChunk::MIN_Y + 1, i >> 4, BlockState("test:block_" + std::to_string(i)));
        verify(7u, 5u);
        const SubChunk &large = readOnly.getSubChunk(0);
        require(large.getPotentialRandomTickState(0, 0, 0) == &large.getBlock(0, 0, 0)
                        && large.getPotentialRandomTickState(0, 1, 0) == &large.getBlock(0, 1, 0),
                "large palette did not fall back to classifying sampled entries");
    });
    check("the top network section changes after edits", []() {
        LevelChunk chunk(0, 0);
        require(chunk.getNetworkSubChunkCount() == 0, "Empty chunk had a top section");
        chunk.setBlock(0, LevelChunk::MAX_Y, 0, BlockState("minecraft:stone"));
        require(chunk.getNetworkSubChunkCount() == LevelChunk::SUB_CHUNK_COUNT, "Top block did not extend the chunk");
        chunk.setDimension(DimensionType::Nether);
        require(chunk.getNetworkSubChunkCount() == 0, "Dimension did not update the network range");
        const int first = chunk.getFirstNetworkSubChunk();
        chunk.getSubChunk(first).setBlock(0, 0, 0, BlockState("minecraft:stone"));
        require(chunk.getNetworkSubChunkCount() == 1, "Direct section edit did not extend the chunk");
    });
    check("column surface queries respect local height bounds", []() {
        SubChunk section(0);
        section.setBlock(1, 3, 0, BlockState("minecraft:dirt"));
        section.setBlock(1, 10, 0, BlockState("minecraft:stone"));
        section.setBlock(1, 14, 1, BlockState("minecraft:grass_block"));
        require(section.getHighestBlockY(1, 0, 0, 15) == 10
                        && section.getHighestBlockY(1, 0, 0, 9) == 3
                        && section.getHighestBlockY(1, 0, 4, 9) == -1
                        && section.getHighestBlockY(1, 1, 0, 15) == 14
                        && section.getHighestBlockY(1, 2, 0, 15) == -1,
                "Surface search returned a block outside the column or bounds");

        SubChunk cleared(0);
        cleared.setBlock(1, 3, 0, BlockState("minecraft:stone"));
        cleared.setBlock(1, 3, 0, BlockState());
        BinaryStream persistent;
        cleared.writePersistent(persistent);
        ReadOnlyBinaryStream input(persistent.getBuffer());
        SubChunk restored(0);
        require(restored.readPersistent(input), "Section with an unused palette entry did not reload");
        require(restored.getHighestBlockY(1, 0, 0, 15) == -1, "Implicit air indices produced a surface");
    });
    check("heightmap walks nonempty sections without changing light blocking", []() {
        LevelChunk chunk(0, 0);
        const BlockState stone("minecraft:stone"), leaves("minecraft:oak_leaves"), glass("minecraft:glass");
        chunk.setBlock(0, LevelChunk::MIN_Y, 0, stone);
        chunk.setBlock(0, LevelChunk::MAX_Y, 0, glass);
        chunk.setBlock(15, LevelChunk::MAX_Y, 15, leaves);
        chunk.setBlock(2, 161, 4, stone);
        chunk.setBlock(3, 160, 5, 1, stone);

        LightSystem::computeHeightmap(chunk);
        for (int x = 0; x < 16; ++x) {
            for (int z = 0; z < 16; ++z) {
                int expected = LevelChunk::MIN_Y;
                for (int y = LevelChunk::MAX_Y; y >= LevelChunk::MIN_Y; --y) {
                    const int32_t properties = BlockLightProperties::packed(chunk.getBlock(x, y, z));
                    if (BlockLightProperties::lightFilter(properties) > 1
                        || BlockLightProperties::diffusesSkyLight(properties)) {
                        expected = y + 1;
                        break;
                    }
                }
                require(chunk.getHeight(x, z) == expected, "Bulk heightmap differs from a block-by-block scan");
                LightSystem::updateHeightAt(chunk, x, z);
                require(chunk.getHeight(x, z) == expected, "Single column height differs from a block-by-block scan");
            }
        }
    });
    check("liquid contact crosses empty sections and chunk edges", []() {
        Level level("LiquidEdges", 4, 1, DimensionType::Overworld);
        LevelChunk &west = level.insertChunk(LevelChunk(0, 0));
        LevelChunk &east = level.insertChunk(LevelChunk(1, 0));
        const BlockState water("minecraft:water");
        west.setBlock(3, 128, 3, water);
        east.setBlock(0, 128, 3, water);

        require(!LiquidBlocksFetch::at(level, Vector3f(3.5f, 144.5f, 3.5f)).water,
                "An empty section reported water");
        require(LiquidBlocksFetch::at(level, Vector3f(3.5f, 127.8f, 3.5f)).water,
                "The body probe missed water in the next section");
        require(LiquidBlocksFetch::at(level, Vector3f(15.9f, 128.0f, 3.5f)).water,
                "The body probe missed water in the neighbouring chunk");
    });
    check("active chunks track the sorted columns and their residency", []() {
        Level level("Active", 4, 1, DimensionType::Overworld);
        const int64_t west = BlockTickingQueue::column(-1, 2);
        const int64_t east = BlockTickingQueue::column(1, 2);
        const LevelChunk &resident = level.insertChunk(LevelChunk(1, 2));
        level.setActiveColumns({east, west, east});
        require(level.getActiveColumnOrder() == std::vector<int64_t>{west, east}
                        && level.getActiveChunkOrder() == std::vector<const LevelChunk *>{nullptr, &resident},
                "Sorted columns lost their resident chunk slots");

        const LevelChunk &loaded = level.insertChunk(LevelChunk(-1, 2));
        require(level.getActiveChunkOrder().front() == &loaded, "Arriving chunk did not fill its slot");
        level.extractChunk(1, 2);
        require(level.getActiveChunkOrder().back() == nullptr, "Extracted chunk stayed active");
        level.setActiveColumns({west});
        require(!level.isColumnActive(1, 2) && level.getActiveChunkOrder() == std::vector<const LevelChunk *>{&loaded},
                "Shrinking the active view left stale columns");
        level.dropChunk(-1, 2);
        require(level.getActiveChunkOrder().front() == nullptr, "Dropped chunk stayed active");

        const int64_t northEast = BlockTickingQueue::column(1, -2);
        const int64_t northWest = BlockTickingQueue::column(-1, -2);
        const int64_t origin = BlockTickingQueue::column(0, 0);
        level.setActiveColumns({east, northEast, origin, west, northWest, northEast, west});
        require(level.getActiveColumnOrder() == std::vector<int64_t>{northWest, northEast, origin, west, east},
                "Active columns crossed the axes out of order or kept duplicates");
    });
    try {
        std::filesystem::create_directories(root);
        ServerHost host;
        require(host.acquire(), "Could not acquire host");
        ServerPaths::setRoot(root);
        ServerHostOptions options;
        options.bindAddress = "127.0.0.1";
        options.portOverride = 0;
        options.plugins = false;
        options.properties = {{"level-name", "World"},
                              {"level-seed", "1"},
                              {"max-threads", "1"},
                              {"online-mode", "false"},
                              {"network-encryption", "false"},
                              {"view-distance", "4"},
                              {"tick-distance", "4"},
                              {"auto-compaction-interval", "0"}};
        require(host.start(options), "Could not start host");
        auto &handler = host.getHandler();
        auto &level = handler.getLevel();
        ServerCommandOrigin origin(&handler);
        const NetworkIdentifier id("regression", 1);
        auto inserted = handler.getPlayers().try_emplace(id, id, 9999, nullptr);
        ServerPlayer &player = inserted.first->second;
        player.setName("RegressionPlayer");
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.setOp(true);
        player.moveToLevel(level);
        ServerActor *cow = handler.spawnActor(level, "minecraft:cow", Vector3f(0, 140, 0));
        require(cow != nullptr, "Could not spawn fixture cow");
        cow->setNameTag("Bob, Junior");

        check("block actors replaced during a tick", [&]() {
            BlockActorStore store(level);
            for (int x = 0; x < 3; ++x)
                store.getOrCreate<TickProbe>(Vector3i(x, 100, 0));
            store.tick(handler);
            const auto order = store.findAll<TickProbe>();
            const Vector3i replaced = order[1]->getPosition();
            const Vector3i removed = order[2]->getPosition();
            const Vector3i added(4, 100, 0);
            std::unique_ptr<BlockActor> old;
            order[0]->mAction = [&]() {
                old = store.take(replaced);
                store.getOrCreate<TickProbe>(replaced);
                store.remove(removed);
                store.getOrCreate<TickProbe>(added);
            };
            store.tick(handler);
            require(old && order[1]->mTicks == 1, "The detached actor ticked again");
            require(store.find<TickProbe>(replaced)->mTicks == 1, "The replacement missed its tick");
            require(!store.find(removed) && store.find<TickProbe>(added)->mTicks == 0,
                    "The tick visited a newly added position or restored a removed one");
            order[0]->mAction = {};
            order[0]->mKeep = false;
            store.tick(handler);
            store.tick(handler);
            require(store.findAll<TickProbe>().size() == 2 && store.find<TickProbe>(replaced)->mTicks == 3
                            && store.find<TickProbe>(added)->mTicks == 2,
                    "The next tick used stale actors");
        });
        check("kill dropped stacks", [&]() {
            const ItemStack stack = handler.createItemStack("minecraft:stone", 5);
            auto *first = handler.dropItem(level, Vector3f(1, 140, 1), stack, Vector3f(), 10);
            auto *second = handler.dropItem(level, Vector3f(2, 140, 1), stack, Vector3f(), 10);
            require(first && second, "could not drop selector items");
            require(handler.resolveItemTargets(origin, "@e[type=!item]", 0).empty()
                            && handler.resolveItemTargets(origin, "@e[c=1]", 1).empty(),
                    "item selection ignored exclusions or a shared limit");
            KillCommand kill(handler);
            require(kill.execute(origin, {"@e[type=item,c=1]"}) && first->isRemoved() != second->isRemoved(),
                    "limited kill did not remove one stack");
            require(kill.execute(origin, {"@e[type=minecraft:item]"}) && first->isRemoved() && second->isRemoved()
                            && !cow->isDead() && handler.resolveItemTargets(origin, "@e", 0).empty(),
                    "item-only kill left a stack, killed a cow or matched a removed item");
        });
        check("shared selector count", [&]() {
            const auto players = handler.resolveTargets(origin, "@e[c=1]");
            const auto actors = handler.resolveActorTargets(origin, "@e[c=1]");
            require(players.size() + actors.size() == 1, "c=1 selected both a player and an actor");
            require(handler.resolveActorTargets(origin, "@e[type=cow,c=1]").size() == 1,
                    "Player count consumed a cow-only selector limit");
            require(handler.resolveTargets(origin, "@e[c=2]").size()
                                    + handler.resolveActorTargets(origin, "@e[c=2]").size()
                            == 2,
                    "c=2 was not shared");
        });
        check("selector dimension context", [&]() {
            ExecuteCommandOrigin nether(origin, &player, Vector3f(), Vector3f(),
                                        &handler.getDimension(DimensionType::Nether));
            require(handler.resolveActorTargets(nether, "@e[type=cow]").empty(),
                    "Nether context selected an overworld cow");
            require(handler.resolveTargets(nether, "@e[type=player]").empty(),
                    "Nether context selected an overworld player");
            require(handler.resolveTargets(nether, "@a").size() == 1, "@a left out a player of another dimension");
            World *other = handler.loadWorld("SelectorWorld", true, 1);
            require(other != nullptr, "Could not load the second world");
            ExecuteCommandOrigin elsewhere(origin, &player, Vector3f(), Vector3f(), &other->getOverworld());
            require(handler.resolveTargets(elsewhere, "@a").empty() && handler.resolveTargets(elsewhere, "@r").empty(),
                    "A command of another world selected this world's player");
            std::string error;
            require(handler.unloadWorld("SelectorWorld", error), "Could not unload the second world");
            // torn down with the main thread tasks, never inside the call
            require(handler.getWorlds().find("SelectorWorld") == other, "The world was torn down inside the call");
            ServerTickProbe::runMainThreadTasks(handler);
            require(handler.getWorlds().find("SelectorWorld") == nullptr, "The world was not unloaded after the tick");
        });
        check("quoted selector name", [&]() {
            require(handler.getCommands().dispatch(origin, "testfor @e[name=\"Bob, Junior\"]"),
                    "Quoted comma in entity name was split");
            require(handler.resolveActorTargets(origin, "@e[name=!\"Bob, Junior\"]").empty(),
                    "Quoted name negation was ignored");
            cow->setNameTag("Bob \"Junior\"");
            require(handler.getCommands().dispatch(origin, "testfor @e[name=\"Bob \\\"Junior\\\"\"]"),
                    "Escaped quote in entity name was lost");
            cow->setNameTag("Bob, Junior");
        });
        check("active column loads its stored actors when terrain becomes resident", [&]() {
            const int32_t x = 48;
            const int32_t z = 49;
            const int64_t column = BlockTickingQueue::column(x, z);
            World &world = handler.getWorldOf(level);
            auto &loaded = world.getActorLoadedChunks(DimensionType::Overworld);
            const Vector3f previous = player.getPosition();
            player.setPosition(Vector3f((float) (x * 16) + 0.5f, 100.0f, (float) (z * 16) + 0.5f));

            ServerTickProbe::tickOverworld(handler, world);
            require(level.isColumnActive(x, z) && loaded.count(column) == 0,
                    "Actor storage was loaded before its terrain was resident");

            level.insertChunk(LevelChunk(x, z));
            require(loaded.count(column) == 0, "Inserting terrain ran actor storage synchronously");
            ServerTickProbe::tickOverworld(handler, world);
            require(loaded.count(column) == 1 && level.getBlockActors().isChunkLoaded(x, z),
                    "The unchanged view did not load storage for the arriving column");

            player.setPosition(previous);
            ServerTickProbe::tickOverworld(handler, world);
            require(loaded.count(column) == 0, "The column stayed loaded after the view moved away");
        });
        check("ticking area changes refresh an empty Nether view", [&]() {
            World &world = handler.getWorldOf(level);
            Level &nether = world.getLevel(DimensionType::Nether);
            ServerTickProbe::tickDimension(handler, world, nether);
            const Vector3i block(-32, 70, 48);
            require(!nether.isColumnActive(-2, 3), "The empty Nether has an active test column");

            TickingArea area = TickingArea::box(block, block);
            area.mDimension = DimensionType::Nether;
            area.mName = "regression-nether";
            auto &areas = world.getTickingAreas();
            const auto added = areas.add(world, area);
            ServerTickProbe::tickDimension(handler, world, nether);
            require(nether.isColumnActive(-2, 3), "Adding a ticking area left the Nether view empty");
            ServerTickProbe::tickDimension(handler, world, nether);
            require(nether.isColumnActive(-2, 3), "An unchanged Nether view lost its ticking area");

            areas.remove(world, [&](const TickingArea &entry) { return entry.mId == added.mId; });
            ServerTickProbe::tickDimension(handler, world, nether);
            require(!nether.isColumnActive(-2, 3), "The removed ticking area stayed active in the Nether");
        });
        check("a decoration that lands on a loaded chunk joins its loaded actors", [&]() {
            const int64_t column = ((int64_t) 41 << 32) | (uint32_t) 41;
            std::unordered_set<int64_t> &loaded =
                    handler.getWorldOf(level).getActorLoadedChunks(level.getDimensionType());
            loaded.insert(column);
            level.getBlockActors().loadChunk(41, 41, {}, handler.getCodecContext());

            ChunkLoadResult result;
            result.mX = 41;
            result.mZ = 41;
            Tag chest = Tag::ofCompound();
            chest.putString("id", "Chest");
            chest.putInt("x", 664);
            chest.putInt("y", 70);
            chest.putInt("z", 664);
            result.mBlockActors.push_back(chest);
            Tag position = Tag::ofList(Tag::Type::Float);
            position.addToList(Tag::ofFloat(664.5f));
            position.addToList(Tag::ofFloat(70.0f));
            position.addToList(Tag::ofFloat(665.5f));
            Tag pig = Tag::ofCompound();
            pig.putString("identifier", "minecraft:pig");
            pig.put("Pos", position);
            result.mEntities.push_back(pig);
            LevelPersistenceProbe::storeGenerated(level, result);

            int64_t spawned = 0;
            for (auto &entry: handler.getActors()) {
                const Vector3f at = entry.second->getPosition();
                if (entry.second->isIn(level) && at.x == 664.5f && at.z == 665.5f)
                    spawned = entry.first;
            }
            bool stored = false;
            for (const Tag &entity: level.loadEntities(41, 41))
                stored = stored || (spawned != 0 && entity.getLong("UniqueID", 0) == spawned);
            const bool chestLoaded = level.getBlockActors().find(Vector3i(664, 70, 664)) != nullptr;

            if (spawned != 0)
                handler.removeActor(spawned);
            level.getBlockActors().unloadChunk(41, 41);
            loaded.erase(column);
            require(chestLoaded, "A generated chest did not join the loaded block actors");
            require(spawned != 0, "A generated mob did not join the loaded actors");
            require(stored, "A generated mob was not stored with its unique id");
        });
        check("rights commands take the whole player name", [&]() {
            require(handler.getPlayerByName("Regression") == &player, "A name prefix no longer finds the player");
            require(handler.getPlayerByExactName("regressionplayer") == &player,
                    "The whole name in another case missed");
            require(handler.getPlayerByExactName("Regression") == nullptr, "A name prefix found a player for rights");
            handler.getCommands().dispatch(origin, "deop Regression");
            require(player.isOp(), "Deop of a name prefix took the rights of another player");
        });
        check("unavailable world", [&]() {
            LevelStorage locked;
            require(locked.open(WorldManager::getWorldsDirectory(), "Locked", 0), "Could not lock fixture world");
            require(handler.loadWorld("Locked", false, 1) == nullptr, "Locked world unexpectedly opened");
            require(handler.getWorlds().find("Locked") == nullptr, "Failed world remained registered");
        });
        check("entity saves of a whole pass are one database write", [&]() {
            LevelStorage storage;
            require(storage.open(WorldManager::getWorldsDirectory(), "Batched", 0), "Could not open batch fixture");
            Tag cow = Tag::ofCompound();
            cow.putString("identifier", "minecraft:cow");
            cow.putLong("UniqueID", 987654321);
            Tag chest = Tag::ofCompound();
            chest.putString("id", "Chest");
            chest.putInt("x", 32);
            chest.putInt("y", 64);
            chest.putInt("z", 32);

            storage.beginBatch();
            const uint64_t before = LevelStorage::getWriteCount();
            require(storage.saveEntities(2, 2, {cow}), "A batched entity save failed");
            require(storage.saveEntities(3, 2, {}), "A batched empty entity save failed");
            require(storage.saveBlockEntities(2, 2, {chest}), "A batched block entity save failed");
            require(storage.saveBlockEntities(3, 2, {}), "A batched empty block entity save failed");
            require(LevelStorage::getWriteCount() == before, "A batched save wrote to the database before the commit");
            require(storage.loadEntities(2, 2).empty(), "A batched entity was readable before the commit");
            require(storage.commitBatch(), "The batch commit failed");
            require(LevelStorage::getWriteCount() == before + 1, "The batch was not a single database write");

            const std::vector<Tag> entities = storage.loadEntities(2, 2);
            require(entities.size() == 1 && entities[0].getLong("UniqueID", 0) == 987654321,
                    "The batched entity was not stored");
            require(storage.loadBlockEntities(2, 2).size() == 1, "The batched block entity was not stored");
            require(storage.saveEntities(2, 2, {cow}), "An entity save after the commit failed");
            require(LevelStorage::getWriteCount() == before + 2, "A save after the commit stayed in the batch");
        });
        check("a compaction keeps its database open after the storage closes", [&]() {
            std::function<void()> compaction;
            {
                LevelStorage storage;
                require(storage.open(WorldManager::getWorldsDirectory(), "Compacted", 0),
                        "Could not open compaction fixture");
                require(storage.saveEntities(0, 0, {}), "Could not write compaction fixture");
                compaction = storage.compactionTask();
                require(static_cast<bool>(compaction), "An open storage gave no compaction");
            }
            LevelStorage reopened;
            require(!reopened.open(WorldManager::getWorldsDirectory(), "Compacted", 0),
                    "A pending compaction did not keep its database open");
            compaction();
            compaction = nullptr;
            require(reopened.open(WorldManager::getWorldsDirectory(), "Compacted", 0),
                    "The database stayed open after its compaction");
            require(!static_cast<bool>(LevelStorage().compactionTask()), "A closed storage gave a compaction");
        });
        check("paused gameplay packets", [&]() {
            handler.executeConsoleCommand("time set 1000");
            host.tick(true);
            CommandRequestPacket command;
            command.mCommand = "time set 1234";
            BinaryStream stream;
            command.writeWithHeader(stream, handler.getCodecContext());
            static_cast<NetworkHandler::Listener &>(handler).onDataReceived(id, stream.getBuffer());
            require(level.getTime() == 1000, "Gameplay packet changed paused world time");
            host.tick(false);
            static_cast<NetworkHandler::Listener &>(handler).onDataReceived(id, stream.getBuffer());
            require(level.getTime() == 1234, "Gameplay packet remained blocked after resume");
        });
        check("invalidated loaders survive only inside radius", [&]() {
            player.setPosition(Vector3f(0, 140, 0));
            for (bool teleport: {false, true}) {
                auto &state = player.getChunkStreamState();
                for (int32_t x = 100; x < 124; ++x) {
                    const int64_t hash = ChunkStreamHandler::packChunk(x, 100);
                    state.mInRadius.insert(hash);
                    player.rememberSentChunk(hash);
                    level.registerChunkLoader(player.getRuntimeId(), x, 100);
                    ChunkStreamHandler::invalidateChunk(player, hash);
                }
                if (teleport)
                    ChunkStreamHandler::handleTeleport(handler, player);
                else
                    ChunkStreamHandler::handleViewDistanceChange(handler, player);
                for (int32_t x = 100; x < 124; ++x)
                    require(!level.unregisterChunkLoader(player.getRuntimeId(), x, 100),
                            "Pruning an invalidated chunk retained its loader");
            }
            player.getChunkStreamState() = ChunkStreamState();
            level.unregisterAllChunkLoaders(player.getRuntimeId());
            player.resetChunkStreaming();
        });
        check("a teleport streams the whole view and keeps the chunks still in it", [&]() {
            auto &state = player.getChunkStreamState();
            player.setPosition(Vector3f(0, 140, 0));
            const int64_t kept = ChunkStreamHandler::packChunk(2, 0);
            state.mInRadius.insert(kept);
            player.rememberSentChunk(kept);
            level.registerChunkLoader(player.getRuntimeId(), 2, 0);
            player.setPosition(Vector3f(8, 140, 8));
            ChunkStreamHandler::handleTeleport(handler, player);
            require(player.getSentChunks().count(kept) == 1, "A short teleport dropped a chunk still in view");
            const auto afterTeleport = state.mInRadius;
            ChunkStreamHandler::handleViewDistanceChange(handler, player);
            require(state.mInRadius == afterTeleport, "A teleport did not stream the whole view distance");
            state = ChunkStreamState();
            level.unregisterAllChunkLoaders(player.getRuntimeId());
            player.resetChunkStreaming();
        });
        check("chunk send budget shared across triggers", [&]() {
            auto &state = player.getChunkStreamState();
            // a player waiting for its spawn chunks gets them all in one tick; the tick drops the join burst
            player.setSpawnChunksReady(true);
            host.tick(true);
            player.setPosition(Vector3f(0, 140, 0));
            state.mLastLoaderChunk = ChunkStreamHandler::packChunk(0, 0);
            const size_t budget = ChunkStreamHandler::getSendsPerTick(handler);
            for (int32_t x = 0; x < (int32_t) budget + 1; ++x) {
                level.getChunk(x, 0).setPopulated(true);
                const int64_t hash = ChunkStreamHandler::packChunk(x, 0);
                state.mInRadius.insert(hash);
                player.rememberSentChunk(hash);
                ChunkStreamHandler::invalidateChunk(player, hash);
            }
            const size_t before = player.getSentChunkCount();
            ChunkStreamHandler::tick(handler, player);
            ChunkStreamHandler::tick(handler, player);
            require(player.getSentChunkCount() - before == budget, "Repeated calls exceeded send budget");
            host.tick(true);
            const size_t after = player.getSentChunkCount() - before;
            require(after > budget, "Paused network tick did not renew send budget");
            require(after <= budget * 2, "Paused network tick exceeded send budget after terrain invalidation");
            state = ChunkStreamState();
            level.unregisterAllChunkLoaders(player.getRuntimeId());
            player.resetChunkStreaming();
        });
        check("spawn chunks sent in one tick", [&]() {
            auto &state = player.getChunkStreamState();
            player.setPosition(Vector3f(0, 140, 0));
            state.mLastLoaderChunk = ChunkStreamHandler::packChunk(0, 0);
            for (int32_t x = 0; x < 17; ++x) {
                level.getChunk(x, 0).setPopulated(true);
                const int64_t hash = ChunkStreamHandler::packChunk(x, 0);
                state.mInRadius.insert(hash);
                player.rememberSentChunk(hash);
                ChunkStreamHandler::invalidateChunk(player, hash);
            }
            const size_t before = player.getSentChunkCount();
            ChunkStreamHandler::tick(handler, player);
            require(player.getSentChunkCount() - before == 17, "Spawn chunks waited for the steady budget");
            state = ChunkStreamState();
            level.unregisterAllChunkLoaders(player.getRuntimeId());
            player.resetChunkStreaming();
        });
        check("paused ticks complete terrain without advancing time", [&]() {
            handler.autoSave(true);
            LevelPersistenceProbe::queueOverflow(level);
            const int64_t time = level.getTime();
            host.tick(true);
            require(level.getBlockState(15, 143, 15).mName == "minecraft:diamond_block",
                    "Paused tick did not apply generation overflow");
            host.tick(true);
            require(level.getBlockState(15, 147, 15).mName == "minecraft:diamond_block",
                    "Paused generation backlog did not drain");
            require(level.getTime() == time, "Terrain completion advanced paused time");
        });
        check("large generation queue drains within the change budget", [&]() {
            for (int count: {16384, 65536, 262144}) {
                Level backlog("QueueBenchmark", 4, 1, DimensionType::Overworld);
                LevelPersistenceProbe::queueOverflow(backlog, count, true);
                size_t processed = 0;
                double maxMicros = 0;
                const auto start = std::chrono::steady_clock::now();
                for (;;) {
                    const auto tickStart = std::chrono::steady_clock::now();
                    const size_t batch = backlog.processGeneratedChanges();
                    const double micros = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now()
                                                                                    - tickStart)
                                                  .count();
                    if (batch == 0)
                        break;
                    require(micros < 50000.0, "Generation processing overran a tick");
                    maxMicros = std::max(maxMicros, micros);
                    processed += batch;
                }
                require(processed == (size_t) count, "Generation queue lost pending changes");
                const double totalMicros =
                        std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
                LOG_INFO(LogAreaID::Server, "Queue-only backlog=%d total_us=%.1f max_batch_us=%.1f", count, totalMicros,
                         maxMicros);
            }
        });
        check("pending changes persist off the tick path and precede synchronous loads", [&]() {
            Level pending("PendingAsync", 4, 1);
            require(pending.openStorage(WorldManager::getWorldsDirectory()), "Could not open pending fixture");
            pending.startWorkers(1);
            LevelPersistenceProbe::stagePending(pending, 32, 32, 16384);
            require(pending.processGeneratedChanges() == 0, "Persistence changed the generation budget");
            require(!LevelPersistenceProbe::writing(pending), "A few parked changes were written on a tick");
            const auto start = std::chrono::steady_clock::now();
            pending.saveAll(false);
            const double queuedMicros =
                    std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
            require(LevelPersistenceProbe::writing(pending), "Save did not hand persistence to a worker");
            require(pending.getBlockState(32 * 16, 140, 32 * 16).mName == "minecraft:diamond_block",
                    "Synchronous load missed the pending write");
            LevelPersistenceProbe::stagePending(pending, 35, 35, 1, "minecraft:glowstone");
            pending.processGeneratedChanges();
            LevelPersistenceProbe::finishWrites(pending);
            pending.requestChunkAsync(35, 35);
            LevelPersistenceProbe::finishWrites(pending);
            pending.drainCompletedChunks();
            require(pending.getBlockState(35 * 16, 140, 35 * 16).mName == "minecraft:glowstone",
                    "Asynchronous load missed persisted changes");
            require(pending.getChunk(35, 35).getBlockLight(0, 140, 0) > 0, "Persisted light source was not relit");
            pending.closeStorage();
            Level reopened("PendingAsync", 4, 1);
            require(reopened.openStorage(WorldManager::getWorldsDirectory()), "Could not reopen pending fixture");
            require(reopened.getBlockState(32 * 16 + 15, 203, 32 * 16 + 15).mName == "minecraft:diamond_block",
                    "Pending write lost blocks across close");
            reopened.closeStorage();
            LOG_INFO(LogAreaID::Server, "Async persistence handoff: changes=16384 main_thread_us=%.1f", queuedMicros);
        });
        check("streaming defers a load while persistence is unfinished", [&]() {
            Level gate("WriteGate", 4, 1);
            gate.startWorkers(1);
            std::promise<std::vector<GeneratedBlockChange>> completion;
            LevelPersistenceProbe::holdWrite(gate, 37, 37, completion);
            gate.requestChunkAsync(37, 37);
            const size_t outstanding = LevelPersistenceProbe::outstanding(gate);
            completion.set_value({});
            require(outstanding == 0, "Load was queued before persistence completed");
            gate.closeStorage();
        });
        check("blocks built while a worker decorates their chunk stay", [&]() {
            Level level("BuiltWhilePopulating", 4, 1);
            level.startWorkers(1);
            level.insertChunk(LevelChunk(0, 0)).setPopulated(false);
            level.setBlockState(1, 200, 1, BlockState("minecraft:gold_block"));
            level.requestChunkAsync(0, 0);
            require(level.isChunkRequested(0, 0), "The worker did not take the chunk");
            level.setBlockState(2, 200, 2, BlockState("minecraft:diamond_block"));
            level.setBlockState(3, 200, 3, BlockState("minecraft:diamond_block"));
            level.setBlockState(3, 200, 3, BlockState("minecraft:glowstone"));
            for (int wait = 0; wait < 5000 && !level.isChunkPopulated(0, 0); ++wait) {
                level.drainCompletedChunks();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            require(level.isChunkPopulated(0, 0), "The worker did not decorate the chunk");
            require(level.getBlockState(1, 200, 1).mName == "minecraft:gold_block", "An older block was lost");
            require(level.getBlockState(2, 200, 2).mName == "minecraft:diamond_block",
                    "A block built during the decoration was lost");
            require(level.getBlockState(3, 200, 3).mName == "minecraft:glowstone", "An older edit won");
        });
        check("a damaged section is refused, not fatal", [&]() {
            // version 9, one layer, y 0, a single block whose palette entry is a number
            const std::string raw("\x09\x01\x00\x00\x03\x00\x00\x01\x00\x00\x00", 11);
            ReadOnlyBinaryStream input(raw);
            SubChunk section(0);
            bool refused = false;
            try {
                section.readPersistent(input);
            } catch (const BinaryDataException &) {
                refused = true;
            }
            require(refused, "A palette entry that is no compound was read as a block");
        });
        check("a circuit loaded by a worker answers its lever", [&]() {
            const Vector3i lever(4, 64, 8);
            const Vector3i lamp(5, 64, 8);
            ServerNetworkHandler host("CircuitLoad", "", 1);
            {
                Level built("CircuitLoad", 4, 1);
                require(built.openStorage(WorldManager::getWorldsDirectory()), "Could not open circuit fixture");
                built.insertChunk(LevelChunk(0, 0)).setPopulated(true);
                BlockState off("minecraft:lever");
                off.mStates.putString("lever_direction", "up_north_south");
                off.mStates.putByte("open_bit", 0);
                built.setBlockState(lever.x, lever.y, lever.z, off);
                built.setBlockState(lamp.x, lamp.y, lamp.z, BlockState("minecraft:redstone_lamp"));
                built.closeStorage();
            }
            Level level("CircuitLoad", 4, 1);
            level.setOwner(&host);
            require(level.openStorage(WorldManager::getWorldsDirectory()), "Could not reopen circuit fixture");
            level.startWorkers(1);
            level.requestChunkAsync(0, 0);
            for (int wait = 0; wait < 5000 && !level.isChunkResident(0, 0); ++wait) {
                level.drainCompletedChunks();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            require(level.isChunkResident(0, 0), "The worker did not load the circuit chunk");
            require(level.getBlockState(lever.x, lever.y, lever.z).mName == "minecraft:lever",
                    "The lever was not saved");
            RedstoneSystem::onLeverActivated(host, level, lever, level.getBlockState(lever.x, lever.y, lever.z));
            for (int tick = 0; tick < 6; ++tick) {
                RedstoneSystem::tickCircuit(host, level);
                RedstoneSystem::tick(host, level);
            }
            require(level.getBlockState(lamp.x, lamp.y, lamp.z).mName == "minecraft:lit_redstone_lamp",
                    "A lever loaded with its chunk did not light the lamp beside it");
            level.closeStorage();
        });
        check("a pre-generation goes on after a restart", [&]() {
            uint32_t total = 0;
            {
                Level level("PregenResume", 4, 1);
                require(level.openStorage(WorldManager::getWorldsDirectory()), "Could not open pregen fixture");
                level.startWorkers(1);
                require(!level.isPregenActive() && level.startPregen(100, -100, 3, 40), "The pre-generation did not start");
                total = level.getPregenTotal();
                require(total == 49, "A radius of 3 is no square of 7 by 7 chunks");
                level.closeStorage();
            }
            {
                Level level("PregenResume", 4, 1);
                require(level.openStorage(WorldManager::getWorldsDirectory()), "Could not reopen pregen fixture");
                level.startWorkers(1);
                require(level.isPregenActive() && level.getPregenTotal() == total,
                        "The pre-generation did not go on after a restart");
                require(level.getPregenLimit() == 40, "The pre-generation lost its limit in the restart");
                const auto begin = std::chrono::steady_clock::now();
                for (int wait = 0; wait < 20000 && level.isPregenActive(); ++wait) {
                    level.tick();
                    level.drainCompletedChunks();
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
                require(!level.isPregenActive() && level.getPregenRequested() == total,
                        "The pre-generation did not finish");
                // 49 chunks at 40 a second, four of them at once at most
                require(std::chrono::steady_clock::now() - begin >= std::chrono::milliseconds(1000),
                        "The pre-generation went over its limit");
                require(level.isChunkPopulated(97, -103) && level.isChunkPopulated(103, -97),
                        "The corners of the square were left out");
                level.closeStorage();
            }
            Level level("PregenResume", 4, 1);
            require(level.openStorage(WorldManager::getWorldsDirectory()), "Could not open the finished fixture");
            level.startWorkers(1);
            require(!level.isPregenActive(), "A finished pre-generation started again");
            level.closeStorage();
        });
        check("a load listener can drop a worker chunk before circuit registration", [&]() {
            ServerNetworkHandler host("DropOnLoad", "", 1);
            Level level("DropOnLoad", 4, 1);
            level.setOwner(&host);
            require(level.openStorage(WorldManager::getWorldsDirectory()), "Could not open drop fixture");
            LevelPersistenceProbe::saveEmpty(level, 0, 0);
            bool dropped = false;
            auto &signal = host.getEventBus().after().mChunkLoad;
            const auto listener = signal.subscribe([&](ChunkAfterEvent &event) {
                if (&event.mLevel == &level && event.mChunkX == 0 && event.mChunkZ == 0) {
                    level.dropChunk(0, 0);
                    dropped = true;
                }
            });
            level.startWorkers(1);
            level.requestChunkAsync(0, 0);
            for (int wait = 0; wait < 5000 && !dropped; ++wait) {
                level.drainCompletedChunks();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            signal.unsubscribe(listener);
            require(dropped && !level.isChunkResident(0, 0), "The dropped chunk should stay unloaded");
            level.closeStorage();
        });
        check("failed pending write retains changes and newest states win", [&]() {
            Level pending("PendingRetry", 4, 1);
            require(pending.openStorage(WorldManager::getWorldsDirectory()), "Could not open pending retry fixture");
            pending.startWorkers(1);
            LevelPersistenceProbe::stagePending(pending, 33, 33, 1024);
            LevelPersistenceProbe::failPendingWrite(pending, 33, 33);
            require(pending.getPendingChangeChunkCount() == 1, "Failed persistence discarded its payload");
            LevelPersistenceProbe::stagePending(pending, 33, 33, 1, "minecraft:gold_block");
            pending.saveAll(false);
            LevelPersistenceProbe::finishWrites(pending);
            const auto saved = LevelPersistenceProbe::storedPending(pending, 33, 33);
            require(saved.size() == 1024, "Retry lost or duplicated positions");
            const auto newest = std::find_if(saved.begin(), saved.end(), [](const GeneratedBlockChange &change) {
                return change.mX == 33 * 16 && change.mY == 140 && change.mZ == 33 * 16;
            });
            require(newest != saved.end() && newest->mState->mName == "minecraft:gold_block",
                    "Retry overwrote a newer state");
            LevelPersistenceProbe::stagePending(pending, 34, 34, 1024);
            pending.processGeneratedChanges();
            pending.closeStorage();
            Level reopened("PendingRetry", 4, 1);
            require(reopened.openStorage(WorldManager::getWorldsDirectory()), "Could not reopen pending retry fixture");
            require(reopened.getBlockState(34 * 16, 140, 34 * 16).mName == "minecraft:diamond_block",
                    "Shutdown discarded a pending write");
            reopened.closeStorage();
        });
        check("generation admission pauses under pressure and resumes without losing requests", [&]() {
            Level pressure("Pressure", 4, 1);
            require(pressure.openStorage(WorldManager::getWorldsDirectory()), "Could not open pressure fixture");
            for (int x = 40; x < 64; ++x)
                LevelPersistenceProbe::saveEmpty(pressure, x, 40);
            pressure.startWorkers(1);
            LevelPersistenceProbe::queueOverflow(pressure, 65536, true);
            for (int x = 40; x < 64; ++x)
                pressure.requestChunkAsync(x, 40);
            require(LevelPersistenceProbe::outstanding(pressure) == 0, "Generation ignored backlog pressure");
            while (pressure.processGeneratedChanges() != 0) {
            }
            for (int x = 40; x < 64; ++x)
                pressure.requestChunkAsync(x, 40);
            require(LevelPersistenceProbe::outstanding(pressure)
                            == std::min<size_t>(24, ChunkWorker::MAX_OUTSTANDING_GENERATION),
                    "Worker admission did not enforce its outstanding-result limit");
            for (int round = 0; round < 3; ++round) {
                LevelPersistenceProbe::finishWrites(pressure);
                pressure.drainCompletedChunks();
                for (int x = 40; x < 64; ++x)
                    pressure.requestChunkAsync(x, 40);
                require(LevelPersistenceProbe::outstanding(pressure) <= ChunkWorker::MAX_OUTSTANDING_GENERATION,
                        "Generation exceeded its result credit limit");
            }
            LevelPersistenceProbe::finishWrites(pressure);
            pressure.drainCompletedChunks();
            for (int x = 40; x < 64; ++x)
                require(pressure.isChunkPopulated(x, 40), "Deferred generation request never completed");
            pressure.closeStorage();
        });
        check("a chunk callback can replace ticking areas during startup", [&]() {
            World world(42, "AreaCallbacks", 4, 1);
            Level &flat = world.getOverworld();
            LevelPersistenceProbe::useFlatGenerator(flat);
            flat.setOwner(&handler);
            auto &areas = world.getTickingAreas();
            auto add = [&](int x, int end, const std::string &name) {
                auto area = TickingArea::box(Vector3i(x * 16, 0, 0), Vector3i(end * 16, 0, 0));
                area.mName = name;
                area.mPreload = true;
                return areas.add(world, area);
            };
            add(0, 1, "first");
            add(2, 2, "second");
            auto &signal = handler.getEventBus().after().mChunkPopulate;
            const auto listener = signal.subscribe([&](ChunkAfterEvent &event) {
                if (&event.mLevel == &flat && event.mChunkX == 0) {
                    areas.remove(world, [](const TickingArea &) { return true; });
                    add(3, 3, "second");
                }
            });
            world.attachTickingAreas();
            signal.unsubscribe(listener);
            require(flat.isChunkResident(0, 0) && flat.isChunkResident(3, 0), "the replacement was not preloaded");
            require(!flat.isChunkResident(1, 0) && !flat.isChunkResident(2, 0), "a removed area still loaded chunks");
        });
        check("ticking areas retry chunks deferred by generation pressure", [&]() {
            World &world = handler.getWorldFor(player);
            for (int x = 70; x < 86; ++x)
                LevelPersistenceProbe::saveEmpty(level, x, 70);
            auto area = TickingArea::box(Vector3i(70 * 16, 0, 70 * 16), Vector3i(85 * 16, 0, 70 * 16));
            const std::string areaId = world.getTickingAreas().add(world, area).mId;
            for (int round = 0; round < 8; ++round) {
                LevelPersistenceProbe::finishWrites(level);
                host.tick(true);
            }
            for (int x = 70; x < 86; ++x)
                require(level.isChunkPopulated(x, 70), "Ticking area never retried deferred terrain");
            world.getTickingAreas().remove(world, [&areaId](const TickingArea &entry) { return entry.mId == areaId; });
        });
        check("parked changes of a load discarded at close survive", [&]() {
            Level parked("ParkedClose", 4, 1);
            require(parked.openStorage(WorldManager::getWorldsDirectory()), "Could not open parked close fixture");
            parked.startWorkers(1);
            // fresh terrain keeps the only worker busy: the last load is still queued when close discards it
            for (int x = 90; x < 94; ++x)
                parked.requestChunkAsync(x, 90);
            LevelPersistenceProbe::stagePending(parked, 95, 90, 256, "minecraft:gold_block");
            parked.requestChunkAsync(95, 90);
            require(parked.getPendingChangeChunkCount() == 0, "Load did not take its parked changes");
            parked.closeStorage();
            Level reopened("ParkedClose", 4, 1);
            require(reopened.openStorage(WorldManager::getWorldsDirectory()), "Could not reopen parked close fixture");
            require(reopened.getBlockState(95 * 16, 140, 90 * 16).mName == "minecraft:gold_block",
                    "Close lost the parked changes of a discarded load");
            reopened.closeStorage();
        });
        check("a synchronous load overtaking an async one keeps its parked changes", [&]() {
            Level overtaken("ParkedOvertake", 4, 1);
            require(overtaken.openStorage(WorldManager::getWorldsDirectory()), "Could not open overtake fixture");
            overtaken.startWorkers(1);
            LevelPersistenceProbe::stagePending(overtaken, 96, 90, 256, "minecraft:gold_block");
            overtaken.requestChunkAsync(96, 90);
            require(overtaken.getPendingChangeChunkCount() == 0, "Load did not take its parked changes");
            overtaken.getChunk(96, 90);
            LevelPersistenceProbe::finishWrites(overtaken);
            overtaken.drainCompletedChunks();
            require(overtaken.getBlockState(96 * 16, 140, 90 * 16).mName == "minecraft:gold_block",
                    "Rejected load result dropped its parked changes");
            overtaken.closeStorage();
        });
        check("failed terrain generation releases its claim", [&]() {
            const ThrowOnceGenerator generator;
            TerrainCache cache(generator);
            bool thrown = false;
            try {
                cache.terrain(5, 5);
            } catch (const std::runtime_error &) {
                thrown = true;
            }
            require(thrown, "Generation failure was swallowed");
            // a leftover claim would make this wait forever
            cache.terrain(5, 5);
        });
        check("generation backlog survives close", [&]() {
            Level backlog("Backlog", 4, 1, DimensionType::Overworld);
            require(backlog.openStorage(WorldManager::getWorldsDirectory()), "Could not open fixture level");
            backlog.getChunk(0, 0);
            backlog.startWorkers(1);
            LevelPersistenceProbe::queueOverflow(backlog);
            backlog.closeStorage();
            Level reopened("Backlog", 4, 1, DimensionType::Overworld);
            require(reopened.openStorage(WorldManager::getWorldsDirectory()), "Could not reopen fixture level");
            require(reopened.getBlockState(15, 147, 15).mName == "minecraft:diamond_block",
                    "Generation backlog was lost at close");
            reopened.closeStorage();
        });
        check("explicit save completes disk writes", [&]() {
            level.getChunk(0, 0).setBlock(1, 140, 1, BlockState("minecraft:diamond_block"));
            LevelPersistenceProbe::queueOverflow(level);
            handler.autoSave(true);
            require(!LevelPersistenceProbe::hasPendingSave(level, 0, 0), "Save returned with pending writes");
            require(LevelPersistenceProbe::savedBlock(level, 15, 147, 15, "minecraft:diamond_block"),
                    "Save completed before generation backlog reached storage");
        });
        check("an item taken off the ground stays stored until the save of what took it", [&]() {
            auto &loaded = handler.getWorldOf(level).getActorLoadedChunks(level.getDimensionType());
            const int64_t column = BlockTickingQueue::column(60, 61);
            loaded.insert(column);
            ItemActor *item = handler.dropItem(level, Vector3f(968.5f, 100.0f, 984.5f),
                                               handler.createItemStack("minecraft:stone", 5), Vector3f(), 10);
            const int64_t id = item->getUniqueId();
            handler.saveCheckpoint({}, true);
            require(LevelPersistenceProbe::storesEntity(level, id), "The dropped item was not saved");

            item->setRemoved(true);
            ItemActorHandler::tickItemActors(handler);
            for (int tick = 0; tick < 20; ++tick) {
                level.processDeferredSaves();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            require(level.loadEntities(60, 61).empty(), "An item taken off the ground came back with its column");
            require(LevelPersistenceProbe::storesEntity(level, id),
                    "An item left the disk before the inventory that took it was saved: a crash now would lose it");

            {
                SaveTransaction abandoned;
                require(handler.saveAllActors(&abandoned), "Could not collect the save to abandon");
            }
            require(level.loadEntities(60, 61).empty(), "An item taken off the ground came back after an abandoned save");

            handler.saveCheckpoint({}, true);
            require(!LevelPersistenceProbe::storesEntity(level, id), "The item stayed on the disk after the save");
            loaded.erase(column);
        });
        check("full saves keep dropped items in column order after actors", [&]() {
            auto &loaded = handler.getWorldOf(level).getActorLoadedChunks(level.getDimensionType());
            const int64_t west = ChunkStreamHandler::packChunk(-2, -1);
            const int64_t east = ChunkStreamHandler::packChunk(-1, -1);
            loaded.insert(west);
            loaded.insert(east);
            const Vector3f position(-16.5f, 100.0f, -0.5f);
            ServerActor *pig = handler.spawnActor(level, "minecraft:pig", position);
            const auto stack = handler.createItemStack("minecraft:stone", 3);
            auto &items = handler.getItemEntities();
            const size_t initial = items.size();
            ItemActor *first = handler.dropItem(level, position, stack, Vector3f(), 0);
            ItemActor *second = handler.dropItem(level, position, stack, Vector3f(), 0);
            require(pig && first && second, "Could not create save fixtures");
            require(handler.saveAllActors(), "Could not save mixed actors");
            const auto mixed = level.loadEntities(-2, -1);
            require(mixed.size() == 3 && mixed[0].getLong("UniqueID", 0) == pig->getUniqueId()
                            && mixed[1].getLong("UniqueID", 0) == first->getUniqueId()
                            && mixed[2].getLong("UniqueID", 0) == second->getUniqueId(),
                    "A full save changed actor or item order");

            handler.removeActor(pig->getUniqueId());
            first->setPosition(Vector3f(-16.0f, 100.0f, -0.5f));
            second->setRemoved(true);
            require(handler.saveAllActors(), "Could not save moved items");
            const auto moved = level.loadEntities(-1, -1);
            require(level.loadEntities(-2, -1).empty() && moved.size() == 1
                            && moved.front().getLong("UniqueID", 0) == first->getUniqueId(),
                    "A removed or moved item remained in its previous column");
            items.resize(initial);
            loaded.erase(west);
            loaded.erase(east);
        });
        check("an actor outside the loaded columns is saved where it stands", [&]() {
            const int64_t column = ((int64_t) 40 << 32) | (uint32_t) 40;
            require(handler.getWorldOf(level).getActorLoadedChunks(level.getDimensionType()).count(column) == 0,
                    "The fixture column already has its actors loaded");
            Tag stored = Tag::ofCompound();
            stored.putString("identifier", "minecraft:sheep");
            stored.putLong("UniqueID", 0x7fff00000001);
            level.saveEntities(40, 40, {stored});

            ServerActor *pig = handler.spawnActor(level, "minecraft:pig", Vector3f(648.5f, 100.0f, 648.5f));
            require(pig != nullptr, "Could not spawn the stray pig");
            const int64_t pigId = pig->getUniqueId();
            handler.saveAllActors();
            handler.saveAllActors();

            size_t pigs = 0;
            bool sheep = false;
            for (const Tag &entity: level.loadEntities(40, 40)) {
                pigs += entity.getLong("UniqueID", 0) == pigId ? 1 : 0;
                sheep = sheep || entity.getLong("UniqueID", 0) == 0x7fff00000001;
            }
            handler.removeActor(pigId);
            require(pigs == 1, "An actor outside the loaded columns was not saved once in its column");
            require(sheep, "Saving a stray actor dropped the actors stored in its column");
        });
        check("a checkpoint keeps temporary inputs without closing the screen", [&]() {
            PlayerInventory &inventory = player.getInventory();
            inventory.setCursor(handler.createItemStack("minecraft:stone", 2));
            inventory.setCraftingItem(0, handler.createItemStack("minecraft:stone", 3));
            handler.autoSave(true);
            require(inventory.getCursor().mCount == 2 && inventory.getCraftingItem(0).mCount == 3,
                    "The save took the live inputs");
            Tag saved;
            require(handler.getPlayerDataProvider().loadPlayerData(player.getName(), player.getXuid(), saved),
                    "Could not read the checkpoint player");
            const Tag *inputs = saved.get("FalconReturnItems");
            require(inputs && inputs->getList().size() == 2, "Missing temporary inputs in the checkpoint");
            inventory.setCursor(ItemStack::air());
            inventory.setCraftingItem(0, ItemStack::air());
        });
        check("players leaving together share a checkpoint read back by the next login", [&]() {
            const auto leave = [&](const std::string &name, uint64_t runtimeId, float x) {
                const NetworkIdentifier leaving("leaving", (uint16_t) runtimeId);
                ServerPlayer &gone = handler.getPlayers().try_emplace(leaving, leaving, runtimeId).first->second;
                gone.getAttributes() = ActorAttributes::createPlayerDefaults();
                gone.setName(name);
                gone.moveToLevel(level);
                gone.setPosition(Vector3f(x, 100.0f, 0.5f));
                gone.setLoginState(ServerPlayer::LoginState::Spawned);
                ServerTickProbe::leave(handler, leaving);
                require(handler.getPlayers().count(leaving) == 0, "A player stayed after leaving");
            };
            const auto savedX = [&](const std::string &name) {
                Tag saved;
                if (!handler.getPlayerDataProvider().loadPlayerData(name, "", saved))
                    return 0.0f;
                return saved.get("Pos")->getList()[0].asFloat();
            };

            SaveJournal::waitForWrites();
            const uint64_t before = LevelStorage::getWriteCount();
            leave("LeaverOne", 5001, 11.5f);
            leave("LeaverTwo", 5002, 12.5f);
            require(LevelStorage::getWriteCount() == before, "A leave wrote the world on its own");
            host.tick(true);
            require(savedX("LeaverOne") == 11.5f && savedX("LeaverTwo") == 12.5f,
                    "The checkpoint of a tick missed a player who left");

            // back before the tick that saves the leave
            leave("LeaverOne", 5003, 21.5f);
            ServerPlayer back(NetworkIdentifier("back", 5004), 5004);
            back.setName("leaverone");
            handler.flushDepartedPlayer(back);
            require(savedX("LeaverOne") == 21.5f, "A player back at once read the save before its last leave");

            leave("LeaverTwo", 5005, 22.5f);
            handler.autoSave(true);
            require(savedX("LeaverTwo") == 22.5f, "A full save missed a player who had just left");

            // what a plugin changes as the player leaves is saved
            auto &quits = handler.getEventBus().before().mPlayerLeaveMessage;
            const uint32_t edit = quits.subscribe([&](PlayerLeaveMessageBeforeEvent &event) {
                event.mPlayer.setPosition(Vector3f(41.5f, 100.0f, 0.5f));
                handler.killPlayer(event.mPlayer, "death.attack.generic");
            });
            leave("LeaverTwo", 5007, 40.5f);
            quits.unsubscribe(edit);
            handler.autoSave(true);
            Tag edited;
            require(handler.getPlayerDataProvider().loadPlayerData("LeaverTwo", "", edited)
                            && savedX("LeaverTwo") == 41.5f && edited.getFloat("Health", 20.0f) <= 0.0f,
                    "A death during the leave was not saved");

            // what a plugin does to keep its own data with the player's
            bool savedWhileLeaving = false;
            auto &leaves = handler.getEventBus().after().mPlayerLeave;
            const uint32_t subscription = leaves.subscribe([&](PlayerLeaveAfterEvent &) {
                try {
                    handler.saveCheckpoint({}, true);
                    savedWhileLeaving = true;
                } catch (const std::exception &) {
                }
            });
            leave("LeaverOne", 5006, 31.5f);
            leaves.unsubscribe(subscription);
            require(savedWhileLeaving && savedX("LeaverOne") == 31.5f,
                    "A save asked for while a player leaves failed or missed it");
        });
        check("a player back during a save holds its login, not the tick", [&]() {
            const NetworkIdentifier leaving("held-leaver", 5007);
            ServerPlayer &gone = handler.getPlayers().try_emplace(leaving, leaving, 5007).first->second;
            gone.getAttributes() = ActorAttributes::createPlayerDefaults();
            gone.setName("HeldLeaver");
            gone.moveToLevel(level);
            gone.setPosition(Vector3f(41.5f, 100.0f, 0.5f));
            gone.setLoginState(ServerPlayer::LoginState::Spawned);
            const NetworkIdentifier returning("held-back", 5008);
            ServerPlayer back(returning, 5008);
            back.setName("HeldLeaver");
            {
                const SaveJournalProbe slow;
                handler.saveCheckpoint({}, false);
                ServerTickProbe::leave(handler, leaving);
                require(handler.holdLogin(returning, back), "The login read a save older than the leave");
                require(!slow.expired(), "The login waited for the disk");
            }
            host.tick(true);
            Tag saved;
            require(!handler.holdLogin(returning, back)
                            && handler.getPlayerDataProvider().loadPlayerData("HeldLeaver", "", saved)
                            && saved.get("Pos")->getList()[0].asFloat() == 41.5f,
                    "The held login did not get the save of the leave");
        });
        check("a column with items on the ground unloads without waiting for the disk", [&]() {
            auto &loaded = handler.getWorldOf(level).getActorLoadedChunks(level.getDimensionType());
            const int64_t column = ChunkStreamHandler::packChunk(50, 50);
            const std::unordered_set<int64_t> others = std::exchange(loaded, {column});
            handler.getSaveJournal().finish();
            ItemActor *item = handler.dropItem(level, Vector3f(808.5f, 100.0f, 808.5f),
                                               handler.createItemStack("minecraft:stone", 3), Vector3f(), 0);
            require(item != nullptr, "Could not drop the item");
            const int64_t itemId = item->getUniqueId();
            const auto stored = [&] {
                const std::vector<Tag> entities = level.loadEntities(50, 50);
                return entities.size() == 1 && entities.front().getLong("UniqueID", 0) == itemId;
            };
            {
                const SaveJournalProbe slow;
                require(handler.syncActorPersistence(level, {}) && handler.syncActorPersistence(level, {})
                                && loaded.contains(column),
                        "The column went before its checkpoint was written");
                require(stored(), "The item of the checkpoint could not be read back during the save");
                require(!slow.expired(), "The unload waited for the disk");
            }
            handler.getSaveJournal().finish();
            require(!handler.syncActorPersistence(level, {}) && loaded.empty(),
                    "The column asked for a second checkpoint for the same items");
            require(stored(), "The item was not stored once in its column");
            require(std::none_of(handler.getItemEntities().begin(), handler.getItemEntities().end(),
                                 [&](const auto &other) { return other->getUniqueId() == itemId; }),
                    "The item stayed after its column");
            loaded = others;
        });
        check("plugin transaction isolation and conflicts", [&]() {
            const std::string read = R"({"op":"get","key":"a"})";
            const std::string initial = R"({"op":"commit","changes":[{"key":"a","expected":null,"value":"10"}]})";
            const std::string conflict = R"({"op":"commit","changes":[{"key":"a","expected":"10","value":"5"},
                {"key":"b","expected":"0","value":"5"}]})";
            require(PluginTransactions::call(handler, "shop", initial) == R"({"status":"ok"})",
                    "Could not save an initial balance");
            require(PluginTransactions::call(handler, "shop", conflict) == R"({"status":"conflict"})",
                    "A stale balance was accepted");
            require(PluginTransactions::call(handler, "shop", read) == R"({"status":"ok","value":"10"})",
                    "A failed transaction changed the other balance");
            require(PluginTransactions::call(handler, "other", read) == R"({"status":"ok","value":null})",
                    "Another plugin could read the balance");
        });
        check("explicit save reports disk errors", [&]() {
            const auto metadata = root / "worlds" / "World" / "level.dat";
            std::filesystem::remove(metadata);
            std::filesystem::create_directory(metadata);
            bool rejected = false;
            try {
                handler.autoSave(true);
            } catch (const std::exception &) {
                rejected = true;
            }
            std::filesystem::remove(metadata);
            require(rejected, "Save reported success despite level.dat write failure");
            handler.autoSave(true);
        });
        check("failed async save remains retryable", [&]() {
            Level retry("Retry", 4, 1, DimensionType::Overworld);
            require(retry.openStorage(WorldManager::getWorldsDirectory()), "Could not open retry level");
            retry.getChunk(0, 0).setBlock(1, 140, 1, BlockState("minecraft:diamond_block"));
            retry.startWorkers(1);
            require(LevelPersistenceProbe::failSave(retry), "Worker ignored storage failure");
            require(LevelPersistenceProbe::hasPendingSave(retry, 0, 0), "Worker discarded failed save");
            retry.getChunk(0, 0).clearDirty();
            retry.saveAll(true);
            require(!LevelPersistenceProbe::hasPendingSave(retry, 0, 0), "Retry remained pending");
            require(LevelPersistenceProbe::savedBlock(retry, 1, 140, 1, "minecraft:diamond_block"),
                    "Retry lost the failed snapshot");
            retry.closeStorage();
        });
        check("packed sub-chunk storage reads back for every palette width", [&]() {
            const char *names[] = {
                    "minecraft:stone",   "minecraft:dirt",          "minecraft:cobblestone", "minecraft:sand",
                    "minecraft:gravel",  "minecraft:gold_ore",      "minecraft:iron_ore",    "minecraft:coal_ore",
                    "minecraft:glass",   "minecraft:diamond_block", "minecraft:gold_block",  "minecraft:iron_block",
                    "minecraft:bedrock", "minecraft:bookshelf",     "minecraft:obsidian",    "minecraft:ice",
                    "minecraft:clay",    "minecraft:netherrack",    "minecraft:soul_sand",   "minecraft:glowstone"};
            std::mt19937 random(11);
            for (size_t kinds = 1; kinds <= sizeof(names) / sizeof(names[0]); ++kinds) {
                SubChunk section(3);
                for (int index = 0; index < SubChunk::BLOCK_COUNT; ++index) {
                    if (random() % 4 != 0)
                        section.setBlock(index >> 8, index & 15, (index >> 4) & 15,
                                         BlockState(names[random() % kinds]));
                    section.setBiome(index >> 8, index & 15, (index >> 4) & 15, (uint32_t) (random() % kinds));
                }
                section.setBlock(1, 2, 3, 1, BlockState(names[kinds - 1]));

                BinaryStream persistent;
                section.writePersistent(persistent);
                section.writeBiomes(persistent, true);
                ReadOnlyBinaryStream input(persistent.getBuffer());
                SubChunk read(3);
                require(read.readPersistent(input) && read.readBiomes(input, nullptr), "Packed section did not parse");
                for (int index = 0; index < SubChunk::BLOCK_COUNT; ++index) {
                    const int x = index >> 8, y = index & 15, z = (index >> 4) & 15;
                    require(read.getBlock(x, y, z).getHash() == section.getBlock(x, y, z).getHash()
                                    && read.getBlock(x, y, z, 1).getHash() == section.getBlock(x, y, z, 1).getHash(),
                            "Packed section read back other blocks");
                    require(read.getBiome(x, y, z) == section.getBiome(x, y, z),
                            "Packed section read back other biomes");
                }

                BinaryStream network;
                section.writeNetwork(network);
                ReadOnlyBinaryStream packet(network.getBuffer());
                require(packet.getByte() == SubChunk::STORAGE_VERSION && packet.getByte() == SubChunk::LAYER_COUNT
                                && packet.getByte() == 3,
                        "Network section header changed");
                const int bits = packet.getByte() >> 1;
                const int perWord = 32 / bits;
                std::vector<uint32_t> indices;
                for (int word = 0; word < (SubChunk::BLOCK_COUNT + perWord - 1) / perWord; ++word) {
                    const uint32_t packed = packet.getLInt();
                    for (int slot = 0; slot < perWord && (int) indices.size() < SubChunk::BLOCK_COUNT; ++slot)
                        indices.push_back((packed >> (slot * bits)) & ((1u << bits) - 1u));
                }
                std::vector<int32_t> palette((size_t) packet.getVarInt());
                for (int32_t &entry: palette)
                    entry = packet.getVarInt();
                for (int index = 0; index < SubChunk::BLOCK_COUNT; ++index)
                    require(palette.at(indices[(size_t) index])
                                    == section.getBlock(index >> 8, index & 15, (index >> 4) & 15).getHash(),
                            "Network section indices point at other blocks");
            }
        });
        check("an unknown block is played as info_update and saved back as read", [&]() {
            Tag states = Tag::ofCompound();
            states.putInt("test:stage", 3);
            SubChunk original(0);
            original.setBlock(2, 3, 4, BlockState("test:removed_pack_block", states));
            original.setBlock(5, 6, 7, BlockState("minecraft:stone"));
            BinaryStream written;
            original.writePersistent(written);

            ReadOnlyBinaryStream input(written.getBuffer());
            SubChunk loaded(0);
            require(loaded.readPersistent(input), "A section with an unknown block did not load");
            require(loaded.getBlock(2, 3, 4).mName == "minecraft:info_update"
                            && loaded.getBlock(5, 6, 7).mName == "minecraft:stone"
                            && loaded.getBlock(0, 0, 0).mName == "minecraft:air",
                    "The unknown block was not shown as info_update");
            BinaryStream rewritten;
            loaded.writePersistent(rewritten);
            require(rewritten.getBuffer() == written.getBuffer(), "The unknown block was not saved back unchanged");

            LevelChunk chunk(0, 0);
            chunk.getSubChunk(4) = loaded;
            chunk.pack();
            BinaryStream unpacked;
            chunk.getSubChunk(4).writePersistent(unpacked);
            require(unpacked.getBuffer() == written.getBuffer(), "A packed chunk lost the unknown block");

            SubChunk placed(0);
            placed.setBlock(2, 3, 4, loaded.getBlock(2, 3, 4));
            loaded.setBlock(8, 8, 8, BlockState("minecraft:info_update"));
            BinaryStream mixed;
            loaded.writePersistent(mixed);
            ReadOnlyBinaryStream mixedInput(mixed.getBuffer());
            SubChunk reread(0);
            require(placed.getBlock(2, 3, 4).getPreserved() != nullptr && reread.readPersistent(mixedInput)
                            && reread.getBlock(8, 8, 8).getPreserved() == nullptr
                            && reread.getBlock(2, 3, 4).getPreserved() != nullptr,
                    "A real info_update took the unknown block's place, or a moved one lost it");
        });
        check("a packed chunk unpacks to exactly the same storage", [&]() {
            const char *names[] = {"minecraft:stone", "minecraft:dirt", "minecraft:water", "minecraft:glowstone",
                                   "minecraft:oak_log"};
            std::mt19937 random(3);
            LevelChunk chunk(2, -3);
            for (int i = 0; i < 20000; ++i) {
                const int x = (int) (random() % 16), z = (int) (random() % 16);
                const int32_t y = LevelChunk::MIN_Y + (int32_t) (random() % 200);
                chunk.setBlock(x, y, z, BlockState(names[random() % 5]));
                chunk.setBiomeAt(x, y, z, (uint32_t) (random() % 4));
                chunk.setSkyLight(x, y, z, (int) (random() % 16));
                chunk.setBlockLight(x, y, z, (int) (random() % 16));
            }
            chunk.setBlock(4, 10, 4, 1, BlockState("minecraft:water"));
            const auto persistent = [&chunk]() {
                BinaryStream stream;
                for (int index = 0; index < LevelChunk::SUB_CHUNK_COUNT; ++index)
                    chunk.getSubChunk(index).writePersistent(stream);
                return stream.getBuffer() + chunk.encodeBiomesPersistent(0, LevelChunk::SUB_CHUNK_COUNT);
            };
            const auto light = [&chunk]() {
                std::string levels;
                for (int32_t y = LevelChunk::MIN_Y; y <= LevelChunk::MAX_Y; ++y) {
                    for (int x = 0; x < 16; ++x) {
                        levels += (char) chunk.getSkyLight(x, y, 15 - x);
                        levels += (char) chunk.getBlockLight(x, y, x);
                    }
                }
                return levels;
            };
            const std::string network = chunk.encodeNetwork();
            const std::string stored = persistent();
            const std::string levels = light();

            chunk.pack();
            require(chunk.isPacked(), "Chunk did not pack");
            require(chunk.encodeNetwork() == network && !chunk.isPacked(), "Unpacked chunk encodes differently");
            require(persistent() == stored && light() == levels, "Unpacked chunk lost storage");
            require(chunk.consumeAccessed() && !chunk.consumeAccessed(), "An access was not reported once");
            chunk.getBlock(1, 1, 1);
            require(chunk.consumeAccessed(), "A read of an unpacked chunk was not reported");

            chunk.pack();
            LevelChunk copy(chunk);
            copy.setBlock(1, 1, 1, BlockState("minecraft:dirt"));
            require(chunk.isPacked() && copy.getBlock(1, 1, 1).mName == "minecraft:dirt",
                    "A copy of a packed chunk did not unpack on its own");
        });
        check("light sections fold back to one level and release their table", [&]() {
            LightStorage light;
            light.set(0, 0, 0, 0);
            require(light.isAllocated() && light.get(3, 0, 3) == 0, "Uniform light allocated a section");
            light.set(1, 70, 2, 9);
            light.set(1, -60, 2, 4);
            require(light.get(1, 70, 2) == 9 && light.get(1, -60, 2) == 4 && light.get(2, 70, 2) == 0,
                    "Light levels were not kept");
            light.set(1, 70, 2, 0);
            light.compact();
            require(light.get(1, 70, 2) == 0 && light.get(1, -60, 2) == 4, "Compaction changed a light level");
            light.set(1, -60, 2, 0);
            light.compact();
            light.set(5, 5, 5, 0);
            require(light.get(1, -60, 2) == 0 && light.get(5, 5, 5) == 0, "Released sections kept a level");
        });
        check("inbound packets are read while a large outbound backlog compresses", [&]() {
            FakeConnector *connector = new FakeConnector();
            NetworkHandler network{std::unique_ptr<Connector>(connector)};
            RecordingListener listener;
            network.addListener(&listener);
            network.startIoThread();
            const NetworkIdentifier client("backlog", 1);
            std::shared_ptr<FakePeer> peer = std::make_shared<FakePeer>();
            connector->join(client, peer);
            pumpUntil(network, [&]() { return !listener.mEvents.empty(); }, "Connection never opened");
            network.enableCompression(client, CompressedNetworkPeer::CompressionAlgorithm::ZLib, 0);

            // random bytes keep deflate slow: the backlog outlasts one read pass
            std::mt19937 random(7);
            std::string payload(64 * 1024, '\0');
            for (char &byte: payload)
                byte = (char) random();
            const size_t packets = 1024;
            for (size_t index = 0; index < packets; ++index)
                network.send(client, payload);
            peer->deliver("ping", true);

            require(network.getPendingOutboundBytes(client) > 0, "Queued bytes were not counted");

            pumpUntil(network, [&]() { return listener.mEvents.back() == "data:ping"; }, "Inbound packet never read");
            require(peer->mSentBytes.load() < packets * payload.size() / 2,
                    "Inbound packet waited for the outbound backlog");
            pumpUntil(
                    network, [&]() { return network.getPendingOutboundBytes(client) == 0; },
                    "Queued bytes were never released");
            network.stopIoThread();
        });
        check("between-tick dispatch keeps later packets behind a deferred connection", [&]() {
            RecordingListener listener;
            auto connector = std::make_unique<FakeConnector>();
            FakeConnector &connections = *connector;
            NetworkHandler network{std::move(connector)};
            network.addListener(&listener);
            const NetworkIdentifier first("deferred", 1);
            const NetworkIdentifier second("current", 2);
            auto firstPeer = std::make_shared<FakePeer>();
            auto secondPeer = std::make_shared<FakePeer>();
            network.startIoThread();
            connections.join(first, firstPeer);
            connections.join(second, secondPeer);
            pumpUntil(network, [&]() { return listener.mEvents.size() == 2; }, "Connections never opened");
            listener.mEvents.clear();

            const auto waitForPackets = [&](size_t packets) {
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
                while (network.getPendingInboundCount() < packets) {
                    require(std::chrono::steady_clock::now() < deadline, "The peer's packets did not reach dispatch");
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
            };
            const auto admitAll = [](const NetworkIdentifier &) { return true; };
            firstPeer->deliver("first");
            waitForPackets(1);
            network.runEventsFor([&](const NetworkIdentifier &id) { return id == second; });
            firstPeer->deliver("later");
            secondPeer->deliver("independent");
            waitForPackets(2);
            network.runEventsFor(admitAll);
            require(listener.mEvents == std::vector<std::string>{"data:independent"},
                    "A later packet overtook the deferred packet");
            firstPeer->deliver("next tick");
            waitForPackets(1);
            network.runEvents();
            const std::vector<std::string> ordered{"data:independent", "data:first", "data:later", "data:next tick"};
            require(listener.mEvents == ordered,
                    "The tick changed the order of queued packets");

            firstPeer->deliver("after drain");
            waitForPackets(1);
            network.runEventsFor(admitAll);
            require(listener.mEvents.back() == "data:after drain", "A drained connection stayed deferred");
            network.stopIoThread();
        });
        check("a saturated receive shard gives every peer a turn", [&]() {
            RecordingListener listener;
            auto connector = std::make_unique<FakeConnector>();
            FakeConnector &connections = *connector;
            NetworkHandler network{std::move(connector)};
            network.addListener(&listener);

            const size_t peers = 70;
            const size_t shardMultiple = 840; // divisible by every supported shard count, from one to eight
            const std::string name = "shard-pressure";
            const size_t salt = NetworkIdentifier(name, 0).getHash();
            for (size_t index = 0; index < peers; ++index) {
                auto peer = std::make_shared<FakePeer>();
                connections.join(NetworkIdentifier(name, salt ^ (index * shardMultiple)), peer);
                const std::string payload = std::to_string(index);
                for (size_t packet = 0; packet < 256; ++packet)
                    peer->deliver(payload);
            }
            network.runEvents();
            require(listener.mEvents.size() == peers, "The test connections did not open together");
            listener.mEvents.clear();

            for (int pass = 0; pass < 3; ++pass)
                network.runEvents();
            const std::unordered_set<std::string> seen(listener.mEvents.begin(), listener.mEvents.end());
            require(seen.size() == peers, "A busy receive shard kept serving the same peers");
        });
        check("a reply is read in the state enabled right after the packet it answers", [&]() {
            FakeConnector *connector = new FakeConnector();
            NetworkHandler network{std::unique_ptr<Connector>(connector)};
            RecordingListener listener;
            network.addListener(&listener);
            const NetworkIdentifier client("settings", 1);
            std::shared_ptr<AnsweringPeer> peer = std::make_shared<AnsweringPeer>("pong");
            connector->join(client, peer);
            pumpUntil(network, [&]() { return !listener.mEvents.empty(); }, "Connection never opened");

            // fills the whole per-pass budget, queued before the shard threads start: one pass drains it
            // with the flush and compression switch after it
            network.send(client, std::string(256 * 1024, 'x'));
            network.flush(client);
            network.enableCompression(client, CompressedNetworkPeer::CompressionAlgorithm::ZLib, 0);
            network.startIoThread();
            pumpUntil(network, [&]() { return listener.mEvents.size() >= 2; }, "Reply never read");
            network.stopIoThread();
            require(listener.mEvents.back() == "data:pong", "Reply was read before compression was enabled");
        });
        check("a server close is reported once and stops the connection's data", [&]() {
            FakeConnector *connector = new FakeConnector();
            NetworkHandler network{std::unique_ptr<Connector>(connector)};
            RecordingListener listener;
            network.addListener(&listener);
            network.startIoThread();
            const NetworkIdentifier client("close", 1);
            std::shared_ptr<FakePeer> peer = std::make_shared<FakePeer>();
            connector->join(client, peer);
            peer->deliver("first");
            pumpUntil(network, [&]() { return listener.mEvents.size() >= 2; }, "First packet never read");
            network.closeConnection(client);
            pumpUntil(network, [&]() { return connector->closedCount() == 1; }, "Transport never closed");
            peer->deliver("late");
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            network.runEvents();
            network.stopIoThread();
            const std::vector<std::string> expected = {"open", "data:first", "refused"};
            require(listener.mEvents == expected, "Close was not reported once after the connection's data");
            require(network.getConnectionCount() == 0, "Closed connection still counted");
        });
        check("a connection keeps its packet order across cork, broadcasts and batched sends", [&]() {
            FakeConnector *connector = new FakeConnector();
            NetworkHandler network{std::unique_ptr<Connector>(connector)};
            RecordingListener listener;
            network.addListener(&listener);
            network.startIoThread();
            const NetworkIdentifier client("order", 1);
            std::shared_ptr<OrderPeer> peer = std::make_shared<OrderPeer>();
            connector->join(client, peer);
            pumpUntil(network, [&]() { return !listener.mEvents.empty(); }, "Connection never opened");

            SetActorMotionPacket motion;
            motion.mRuntimeActorId = 7;
            BinaryStream stream;
            motion.writeWithHeader(stream, handler.getCodecContext());
            const std::string encoded = stream.getBuffer();

            network.send(client, std::string("spawn"));
            pumpUntil(network, [&]() { return peer->packets().size() == 1; }, "Initial packet never reached client");
            network.cork();
            network.send(client, std::string("move"));
            network.sendToAll(std::string("chat"));
            network.sendToMany({client}, motion, handler.getCodecContext());
            const std::reference_wrapper<const NetworkIdentifier> viewers[] = {std::cref(client)};
            const NetworkHandler::BroadcastPacket packets[] = {{motion}};
            require(network.sendCorkedToMany(viewers, packets, handler.getCodecContext()), "Corked send was rejected");
            network.send(client, motion, handler.getCodecContext());
            require(network.getPendingOutboundBytes(client) == 4 + 3 * encoded.size(),
                    "Unqueued corked bytes were missing from backpressure");
            network.uncork();
            network.sendToAll(std::string("tick"));
            network.send(client, std::string("disconnect"));
            const std::vector<std::string> expected = {"spawn", "move", "chat", encoded, encoded, encoded, "tick",
                                                       "disconnect"};
            pumpUntil(network, [&]() { return peer->packets().size() >= expected.size(); },
                      "Packets never reached the connection");
            network.stopIoThread();
            require(peer->packets() == expected, "Packets reached the connection out of order");
            require(network.getPendingOutboundBytes(client) == 0, "Drained bytes still counted as pending");
        });
        check("crowded broadcasts share encoding and bound queued commands", [&]() {
            class CountedMotion : public SetActorMotionPacket {
            public:
                void write(BinaryStream &stream, const PacketCodecContext &context) const override {
                    ++mWrites;
                    SetActorMotionPacket::write(stream, context);
                }

                mutable size_t mWrites = 0;
            };

            auto connector = std::make_unique<FakeConnector>();
            const NetworkIdentifier first("audience", 1);
            const NetworkIdentifier second("other-audience", 1);
            auto firstPeer = std::make_shared<OrderPeer>();
            auto secondPeer = std::make_shared<OrderPeer>();
            connector->join(first, firstPeer);
            connector->join(second, secondPeer);
            NetworkHandler network(std::move(connector));
            network.runEvents();
            require(network.getConnectionCount() == 2, "Broadcast peers did not connect");

            CountedMotion common;
            CountedMotion onlySecond;
            common.mRuntimeActorId = 7;
            onlySecond.mRuntimeActorId = 8;
            const PacketCodecContext &context = handler.getCodecContext();
            BinaryStream commonStream;
            BinaryStream secondStream;
            common.writeWithHeader(commonStream, context);
            onlySecond.writeWithHeader(secondStream, context);
            const std::string commonBytes = commonStream.getBuffer();
            const std::string secondBytes = secondStream.getBuffer();
            common.mWrites = 0;
            onlySecond.mWrites = 0;

            const std::vector<NetworkIdentifier> audience = {first, second};
            const std::reference_wrapper<const NetworkIdentifier> viewers[] = {std::cref(first), std::cref(second)};
            const NetworkHandler::BroadcastPacket packets[] = {{common}, {onlySecond, &first}};
            constexpr size_t broadcasts = 129;
            std::vector<std::string> expectedFirst(1 + broadcasts, commonBytes);
            std::vector<std::string> expectedSecond = {commonBytes};
            network.cork();
            network.sendToMany(audience, common, context);
            for (size_t index = 0; index < broadcasts; ++index) {
                require(network.sendCorkedToMany(viewers, packets, context), "Grouped send was rejected");
                expectedSecond.push_back(commonBytes);
                expectedSecond.push_back(secondBytes);
            }
            require(common.mWrites == broadcasts + 1 && onlySecond.mWrites == broadcasts,
                    "Broadcasts encoded the same packet again for another viewer");
            network.uncork();

            require(network.getPendingOutboundCount() == 8, "Broadcasts were not grouped into bounded batches");
            const size_t commonPending = expectedFirst.size() * commonBytes.size();
            require(network.getPendingOutboundBytes(first) == commonPending
                            && network.getPendingOutboundBytes(second) == commonPending + broadcasts * secondBytes.size(),
                    "Pending bytes did not match each viewer's queued packets");
            network.runEvents();
            require(firstPeer->packets() == expectedFirst && secondPeer->packets() == expectedSecond,
                    "Broadcast batches changed packet order or the excluded audience");
            require(network.getPendingOutboundBytes(first) == 0 && network.getPendingOutboundBytes(second) == 0,
                    "Broadcast batches left drained bytes pending");

            network.closeConnection(second);
            network.runEvents();
            network.cork();
            network.sendToMany(audience, common, context);
            network.uncork();
            network.runEvents();
            expectedFirst.push_back(commonBytes);
            require(firstPeer->packets() == expectedFirst && secondPeer->packets() == expectedSecond,
                    "Closing one peer changed delivery to another peer with the same connection number");
        });
        handler.getPlayers().clear();
        host.stop();
        ServerPaths::setRoot(previousRoot);
        host.release();
        std::filesystem::remove_all(root);
    } catch (const std::exception &error) {
        ++failures;
        LOG_ERROR(LogAreaID::Server, "Fixture failure: %s", error.what());
        ServerPaths::setRoot(previousRoot);
    }
    BedrockLog::flush();
    return failures == 0 ? 0 : 1;
}
