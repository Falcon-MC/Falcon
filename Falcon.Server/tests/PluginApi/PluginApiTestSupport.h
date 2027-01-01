#pragma once

#include <falcon/Falcon.hpp>

#include "PluginApiCoverage.h"

#include "Falcon/Plugin/LoadedPlugin.h"
#include "Falcon/Plugin/PluginApiGuard.h"
#include "Falcon/Plugin/PluginManager.h"
#include "Falcon/Plugin/PluginServerApi.h"
#include "Network/NetworkIdentifier.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/BlockState.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"

#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

class Packet;

// reaches the parts of the tick a test runs alone
class ServerTickProbe {
public:
    static void flushPostedTasks(ServerNetworkHandler &owner) {
        std::vector<std::function<void()>> tasks;
        tasks.swap(owner.mMainThreadTasks);
        for (const auto &task: tasks)
            task();
    }

    static void listen(ServerNetworkHandler &owner, bool listening) {
        owner.mIsListening = listening;
    }

    static void removeSimulated(ServerNetworkHandler &owner) {
        owner._removeSimulatedPlayers();
    }

    static void useItem(ServerNetworkHandler &owner, ServerPlayer &player) {
        owner.mCurrentTick += 10;
        owner._useHeldItem(player, false);
    }

    // for what waits a few ticks between two uses
    static void wait(ServerNetworkHandler &owner, int64_t ticks) {
        owner.mCurrentTick += ticks;
    }

    static void advanceItemUse(ServerNetworkHandler &owner, ServerPlayer &player, int64_t ticks) {
        owner.mCurrentTick += ticks;
        owner._tickItemUse(player);
    }

    static void applyPendingMove(ServerNetworkHandler &owner, ServerPlayer &player) {
        owner._applyPendingPlayerMove(player);
    }

    static Tag writePlayerData(ServerNetworkHandler &owner, const ServerPlayer &player) {
        return owner._writePlayerData(player);
    }

    static bool isStopping(const ServerNetworkHandler &owner) {
        return owner.mStopRequested;
    }
};

class LevelPersistenceProbe {
public:
    // as a chunk thread hands one over
    static void generated(Level &level, LevelChunk chunk) {
        ChunkLoadResult result;
        result.mX = chunk.getX();
        result.mZ = chunk.getZ();
        result.mChunk = std::make_unique<LevelChunk>(std::move(chunk));
        result.mGenerated = true;
        level.mCompletedChunks.push_back(std::move(result));
        level.drainCompletedChunks();
    }
};

namespace PluginApiTests {
    inline void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    // says what came instead
    template <typename A, typename B>
    void same(const A &actual, const B &expected, const std::string &what) {
        if (actual == expected)
            return;
        if constexpr (std::is_arithmetic_v<A> && std::is_arithmetic_v<B>)
            throw std::runtime_error(what + ": " + std::to_string(actual) + " instead of " + std::to_string(expected));
        else if constexpr (std::is_convertible_v<A, std::string> && std::is_convertible_v<B, std::string>)
            throw std::runtime_error(what + ": \"" + std::string(actual) + "\" instead of \"" + std::string(expected)
                                     + "\"");
        else
            throw std::runtime_error(what);
    }

    inline void near(double actual, double expected, const std::string &what) {
        if (!(std::fabs(actual - expected) < 1e-3))
            throw std::runtime_error(what + ": " + std::to_string(actual) + " instead of " + std::to_string(expected));
    }

    struct SentPacket {
        std::string mPlayer;
        uint32_t mId = 0;
        // after the header
        std::string mBody;
    };

    class SurfacePlugin : public falcon::Plugin {};

    // a server with one world, a stone floor under y 100, one player in survival and the plugin under test; the C++
    // wrapper runs on the counting table
    class Server {
    public:
        static constexpr int32_t FLOOR = 99;

        ServerNetworkHandler mOwner{"Plugin API", "", 20};
        Level &mLevel;
        LoadedPlugin mLoaded;
        ServerPlayer &mPlayer;
        // what the players' connections were sent since the last clear
        std::vector<SentPacket> mSent;

        Server();

        ~Server();

        Server(const Server &) = delete;

        Server &operator=(const Server &) = delete;

        ServerPlayer &join(const std::string &name, uint64_t runtimeId, const Vector3f &position);

        falcon::Plugin &plugin() {
            return *falcon::detail::gInstance;
        }

        falcon::Level world() {
            return falcon::Level(reinterpret_cast<FalconLevel *>(&mLevel));
        }

        falcon::Player player() {
            return of(mPlayer);
        }

        static falcon::Player of(ServerPlayer &player) {
            return falcon::Player(reinterpret_cast<FalconPlayer *>(&player));
        }

        static Actor &actorOf(const falcon::Entity &entity) {
            return *reinterpret_cast<Actor *>(entity.handle());
        }

        falcon::Entity spawn(const std::string &type, const falcon::Vec3 &position);

        // ticks of the whole server
        void tick(int count = 1);

        void flush() {
            ServerTickProbe::flushPostedTasks(mOwner);
        }

        void setBlock(const Vector3i &position, const std::string &name, const std::string &states = "");

        std::string blockAt(const Vector3i &position) const {
            return mLevel.getBlockState(position.x, position.y, position.z).mName;
        }

        // as the player's client sends it
        void receive(ServerPlayer &from, Packet &packet);

        // the player's client clicks a block with the held item, or hits or uses an entity; face 1 is the top
        void clickBlock(ServerPlayer &from, const Vector3i &position, int32_t face = 1);

        void clickEntity(ServerPlayer &from, const falcon::Entity &entity, bool attack);

        void hold(const std::string &item, uint32_t count = 1);

        size_t sentCount(uint32_t packetId, const std::string &player = "Tester") const;

        const SentPacket &lastSent(uint32_t packetId, const std::string &player = "Tester") const;

        // the last packet of that kind, decoded
        template <typename T>
        T sent(const std::string &player = "Tester");

    private:
        PluginApiGuard::CallScope mScope;
        uint64_t mPackets = 0;
        uint32_t mClicks = 0;
    };

    void decode(ServerNetworkHandler &owner, const SentPacket &sent, Packet &packet);

    template <typename T>
    T Server::sent(const std::string &player) {
        T packet;
        decode(mOwner, lastSent((uint32_t) packet.getId(), player), packet);
        return packet;
    }

    // listens to one event type while it lives; every event heard is counted and its type checked
    template <typename T>
    class Watch {
    public:
        explicit Watch(std::function<void(T &)> handler = nullptr,
                       falcon::EventPriority priority = falcon::EventPriority::Normal, bool ignoreCancelled = false)
                : mHandler(std::move(handler)) {
            mId = falcon::detail::gInstance->events().on<T>(
                    [this](T &event) {
                        ++mCalls;
                        if (event.type() != T::TYPE)
                            mProblem = "an event of another type was heard";
                        try {
                            if (mHandler)
                                mHandler(event);
                        } catch (const std::exception &error) {
                            mProblem = error.what();
                        }
                    },
                    priority, ignoreCancelled);
            require(mId != 0, "the listener was refused");
        }

        ~Watch() {
            falcon::detail::gInstance->events().off(mId);
        }

        Watch(const Watch &) = delete;

        Watch &operator=(const Watch &) = delete;

        int calls() const {
            return mCalls;
        }

        // heard exactly that often since the last check, and nothing was wrong with what it saw
        void expect(int count, const std::string &what) {
            if (!mProblem.empty())
                throw std::runtime_error(what + ": " + mProblem);
            if (mCalls != count)
                throw std::runtime_error(what + ": heard " + std::to_string(mCalls) + " times instead of "
                                         + std::to_string(count));
            mCalls = 0;
        }

        void atLeastOnce(const std::string &what) {
            if (!mProblem.empty())
                throw std::runtime_error(what + ": " + mProblem);
            if (mCalls == 0)
                throw std::runtime_error(what + ": never heard");
            mCalls = 0;
        }

        void handle(std::function<void(T &)> handler) {
            mHandler = std::move(handler);
        }

    private:
        std::function<void(T &)> mHandler;
        uint64_t mId = 0;
        int mCalls = 0;
        std::string mProblem;
    };

    struct Case {
        std::string mName;
        std::function<void(Server &server)> mRun;
    };

    // each file's cases, every one on a server of its own
    std::vector<Case> entityCases();

    std::vector<Case> playerCases();

    std::vector<Case> presentationCases();

    std::vector<Case> itemCases();

    std::vector<Case> worldCases();

    std::vector<Case> contentCases();

    std::vector<Case> serverCases();

    std::vector<Case> badArgumentCases();

    std::vector<Case> playerEventCases();

    std::vector<Case> loginEventCases();

    std::vector<Case> entityEventCases();

    std::vector<Case> blockEventCases();

    std::vector<Case> inventoryEventCases();

    std::vector<Case> serverEventCases();

    std::vector<Case> wasmCases();

    std::vector<Case> wasmEventCases();
}
