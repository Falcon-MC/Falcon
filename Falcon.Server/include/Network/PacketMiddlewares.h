#pragma once

#include "Protocol/MinecraftPacketIds.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// makes a player wait at a step of the login, or one of its packets, until every middleware answered, one after the
// other. Sessions are runtime ids: never reused, unlike an address and port. Main thread only
class PacketMiddlewares {
public:
    using Clock = std::chrono::steady_clock;

    enum class Step : uint8_t {
        // the account is checked, the player has no packs yet
        Login,
        // the terrain is sent, the client still shows its loading screen
        Spawn,
        Packet,
    };

    enum class Priority : uint8_t { Lowest, Low, Normal, High, Highest, Monitor };

    enum class Answer : uint8_t {
        Next,
        Drop,
        Disconnect,
        // nobody answered in time
        Expired,
    };

    struct Call {
        uint64_t mToken;
        uint64_t mSession;
        Step mStep;
        MinecraftPacketIds mPacketId;
        // after the header, empty at a step of the login
        const std::string &mData;
    };

    using Handler = std::function<void(const Call &)>;
    // the reason is empty unless the answer is Disconnect
    using Done = std::function<void(Answer, const std::string &reason)>;

    struct Middleware {
        const void *mOwner = nullptr;
        std::string mName;
        Step mStep = Step::Packet;
        std::vector<MinecraftPacketIds> mPackets;
        Priority mPriority = Priority::Normal;
        // a single time for each session
        bool mOnce = false;
        bool mWhileLoading = false;
        bool mWhileSpawned = true;
        // 0 for every session
        uint64_t mSession = 0;
        Handler mHandler;
    };

    static constexpr std::chrono::seconds MAX_WAIT{30};
    static constexpr size_t MAX_QUEUED_PACKETS = 64;

    uint64_t add(Middleware middleware);

    // false when it belongs to another owner or is gone
    bool remove(uint64_t id, const void *owner);

    // what its middlewares were still asked is dropped: a check never becomes a yes
    void removeOwner(const void *owner);

    bool watches(Step step, uint64_t session) const;

    bool watches(MinecraftPacketIds packetId) const {
        return !mWatchedPackets.empty() && mWatchedPackets.contains(packetId);
    }

    // done runs once, before this returns when every middleware answers at once; never after forget
    void hold(Step step, uint64_t session, Done done);

    // a packet waits behind the ones of its kind already held
    void holdPacket(uint64_t session, bool spawned, MinecraftPacketIds packetId, std::string data, Done done);

    // false for a token already answered, given up on, or asked to another owner
    bool settle(uint64_t token, const void *owner, Answer answer, const std::string &reason);

    // the session is gone: nothing it waited for goes on
    void forget(uint64_t session);

    void expire(Clock::time_point now = Clock::now());

private:
    struct Wait;

    using WaitPtr = std::shared_ptr<Wait>;
    using QueueKey = std::pair<uint64_t, MinecraftPacketIds>;

    WaitPtr _prepare(Step step, uint64_t session, bool spawned, MinecraftPacketIds packetId, std::string data,
                     Done done) const;

    void _run(const WaitPtr &wait);

    void _finish(const WaitPtr &wait, Answer answer, const std::string &reason);

    void _runQueue(const QueueKey &key);

    void _erase(uint64_t id);

    void _dropWaitsOn(uint64_t id);

    std::map<uint64_t, Middleware> mMiddlewares;
    std::unordered_map<MinecraftPacketIds, size_t> mWatchedPackets;
    // by the token of the middleware each one waits for
    std::map<uint64_t, WaitPtr> mWaits;
    // the first of each queue is the one being held
    std::map<QueueKey, std::deque<WaitPtr>> mQueues;
    std::unordered_map<uint64_t, std::vector<uint64_t>> mRanOnce;
    uint64_t mNextId = 1;
    uint64_t mNextToken = 1;
};
