#include "Network/PacketMiddlewares.h"

#include "Core/Debug/BedrockLog.h"

#include <algorithm>

struct PacketMiddlewares::Wait {
    Step mStep;
    uint64_t mSession;
    MinecraftPacketIds mPacketId;
    std::string mData;
    Done mDone;
    // fixed when the wait begins, in the order they run
    std::vector<uint64_t> mMiddlewares;
    size_t mNext = 0;
    uint64_t mCurrent = 0;
    uint64_t mToken = 0;
    Clock::time_point mDeadline;
    bool mRunning = false;
    bool mAnswered = false;
    bool mOver = false;
    Answer mAnswer = Answer::Next;
    std::string mReason;
};

uint64_t PacketMiddlewares::add(Middleware middleware) {
    const uint64_t id = mNextId++;
    for (const MinecraftPacketIds packetId: middleware.mPackets)
        ++mWatchedPackets[packetId];
    mMiddlewares.emplace(id, std::move(middleware));
    return id;
}

bool PacketMiddlewares::remove(uint64_t id, const void *owner) {
    const auto found = mMiddlewares.find(id);
    if (found == mMiddlewares.end() || found->second.mOwner != owner)
        return false;
    _erase(id);
    _dropWaitsOn(id);
    return true;
}

void PacketMiddlewares::removeOwner(const void *owner) {
    std::vector<uint64_t> owned;
    for (const auto &[id, middleware]: mMiddlewares) {
        if (middleware.mOwner == owner)
            owned.push_back(id);
    }
    // all of them first: a wait that ends must not start another one of this owner
    for (const uint64_t id: owned)
        _erase(id);
    for (const uint64_t id: owned)
        _dropWaitsOn(id);
}

bool PacketMiddlewares::watches(Step step, uint64_t session) const {
    return std::any_of(mMiddlewares.begin(), mMiddlewares.end(), [step, session](const auto &entry) {
        return entry.second.mStep == step && (entry.second.mSession == 0 || entry.second.mSession == session);
    });
}

void PacketMiddlewares::hold(Step step, uint64_t session, Done done) {
    _run(_prepare(step, session, false, MinecraftPacketIds{}, {}, std::move(done)));
}

void PacketMiddlewares::holdPacket(uint64_t session, bool spawned, MinecraftPacketIds packetId, std::string data,
                                   Done done) {
    const QueueKey key(session, packetId);
    const auto queue = mQueues.find(key);
    if (queue != mQueues.end() && queue->second.size() > MAX_QUEUED_PACKETS) {
        done(Answer::Drop, {});
        return;
    }
    const WaitPtr wait = _prepare(Step::Packet, session, spawned, packetId, std::move(data), std::move(done));
    if (queue != mQueues.end()) {
        queue->second.push_back(wait);
        return;
    }
    mQueues[key].push_back(wait);
    _runQueue(key);
}

bool PacketMiddlewares::settle(uint64_t token, const void *owner, Answer answer, const std::string &reason) {
    const auto found = mWaits.find(token);
    if (found == mWaits.end())
        return false;
    const WaitPtr wait = found->second;
    const auto middleware = mMiddlewares.find(wait->mCurrent);
    if (middleware == mMiddlewares.end() || middleware->second.mOwner != owner)
        return false;

    mWaits.erase(found);
    wait->mAnswered = true;
    wait->mAnswer = answer;
    wait->mReason = reason;
    // answered inside its handler: the loop that called it goes on
    if (!wait->mRunning)
        _run(wait);
    return true;
}

void PacketMiddlewares::forget(uint64_t session) {
    for (auto it = mWaits.begin(); it != mWaits.end();) {
        if (it->second->mSession == session) {
            it->second->mOver = true;
            it = mWaits.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = mQueues.lower_bound(QueueKey(session, MinecraftPacketIds{}));
         it != mQueues.end() && it->first.first == session;) {
        for (const WaitPtr &wait: it->second)
            wait->mOver = true;
        it = mQueues.erase(it);
    }
    mRanOnce.erase(session);

    std::vector<uint64_t> own;
    for (const auto &[id, middleware]: mMiddlewares) {
        if (middleware.mSession == session)
            own.push_back(id);
    }
    for (const uint64_t id: own)
        _erase(id);
}

void PacketMiddlewares::expire(Clock::time_point now) {
    std::vector<WaitPtr> late;
    for (const auto &entry: mWaits) {
        if (now >= entry.second->mDeadline)
            late.push_back(entry.second);
    }
    for (const WaitPtr &wait: late) {
        // ended by the one before it
        if (wait->mOver || wait->mAnswered)
            continue;
        const auto middleware = mMiddlewares.find(wait->mCurrent);
        LOG_WARN(LogAreaID::Network, "The middleware %s did not answer in %lld seconds",
                 middleware == mMiddlewares.end() ? "" : middleware->second.mName.c_str(),
                 (long long) MAX_WAIT.count());
        _finish(wait, Answer::Expired, {});
    }
}

PacketMiddlewares::WaitPtr PacketMiddlewares::_prepare(Step step, uint64_t session, bool spawned,
                                                       MinecraftPacketIds packetId, std::string data,
                                                       Done done) const {
    const WaitPtr wait = std::make_shared<Wait>();
    wait->mStep = step;
    wait->mSession = session;
    wait->mPacketId = packetId;
    wait->mData = std::move(data);
    wait->mDone = std::move(done);
    wait->mDeadline = Clock::now() + MAX_WAIT;

    for (const auto &[id, middleware]: mMiddlewares) {
        if (middleware.mStep != step || (middleware.mSession != 0 && middleware.mSession != session))
            continue;
        if (step == Step::Packet
            && (!(spawned ? middleware.mWhileSpawned : middleware.mWhileLoading)
                || std::find(middleware.mPackets.begin(), middleware.mPackets.end(), packetId)
                           == middleware.mPackets.end()))
            continue;
        wait->mMiddlewares.push_back(id);
    }
    // the map is in the order they were added
    std::stable_sort(wait->mMiddlewares.begin(), wait->mMiddlewares.end(), [this](uint64_t left, uint64_t right) {
        return mMiddlewares.at(left).mPriority < mMiddlewares.at(right).mPriority;
    });
    return wait;
}

void PacketMiddlewares::_run(const WaitPtr &wait) {
    while (!wait->mOver) {
        if (wait->mAnswered && wait->mAnswer != Answer::Next) {
            _finish(wait, wait->mAnswer, wait->mReason);
            return;
        }
        if (wait->mNext == wait->mMiddlewares.size()) {
            _finish(wait, Answer::Next, {});
            return;
        }

        const uint64_t id = wait->mMiddlewares[wait->mNext++];
        const auto ran = mRanOnce.find(wait->mSession);
        if (ran != mRanOnce.end() && std::find(ran->second.begin(), ran->second.end(), id) != ran->second.end())
            continue;
        const auto found = mMiddlewares.find(id);
        // gone before its turn: the check it had to make is not made
        if (found == mMiddlewares.end()) {
            _finish(wait, Answer::Drop, {});
            return;
        }
        if (found->second.mOnce)
            mRanOnce[wait->mSession].push_back(id);

        wait->mCurrent = id;
        wait->mToken = mNextToken++;
        wait->mAnswered = false;
        mWaits.emplace(wait->mToken, wait);
        // a copy: the handler may remove its own middleware
        const Handler handler = found->second.mHandler;
        wait->mRunning = true;
        handler(Call{wait->mToken, wait->mSession, wait->mStep, wait->mPacketId, wait->mData});
        wait->mRunning = false;
        if (!wait->mAnswered)
            return;
    }
}

void PacketMiddlewares::_finish(const WaitPtr &wait, Answer answer, const std::string &reason) {
    if (wait->mOver)
        return;
    wait->mOver = true;
    mWaits.erase(wait->mToken);
    // out of the wait first: it may forget the session
    const Done done = std::move(wait->mDone);
    const std::string message = reason;
    done(answer, message);

    if (wait->mStep != Step::Packet)
        return;
    const QueueKey key(wait->mSession, wait->mPacketId);
    const auto queue = mQueues.find(key);
    if (queue == mQueues.end() || queue->second.empty() || queue->second.front() != wait)
        return;
    queue->second.pop_front();
    _runQueue(key);
}

void PacketMiddlewares::_runQueue(const QueueKey &key) {
    const auto queue = mQueues.find(key);
    if (queue == mQueues.end())
        return;
    if (queue->second.empty()) {
        mQueues.erase(queue);
        return;
    }
    const WaitPtr wait = queue->second.front();
    wait->mDeadline = Clock::now() + MAX_WAIT;
    _run(wait);
}

void PacketMiddlewares::_erase(uint64_t id) {
    const auto found = mMiddlewares.find(id);
    if (found == mMiddlewares.end())
        return;
    for (const MinecraftPacketIds packetId: found->second.mPackets) {
        const auto watched = mWatchedPackets.find(packetId);
        if (--watched->second == 0)
            mWatchedPackets.erase(watched);
    }
    // destroyed once out of the map: the owner's code runs then, and may come back here
    const auto erased = mMiddlewares.extract(found);
}

void PacketMiddlewares::_dropWaitsOn(uint64_t id) {
    std::vector<WaitPtr> stuck;
    for (const auto &entry: mWaits) {
        if (entry.second->mCurrent == id)
            stuck.push_back(entry.second);
    }
    for (const WaitPtr &wait: stuck) {
        if (wait->mOver || wait->mAnswered)
            continue;
        // removed inside its own handler: the loop that called it ends the wait
        if (wait->mRunning) {
            mWaits.erase(wait->mToken);
            wait->mAnswered = true;
            wait->mAnswer = Answer::Drop;
            continue;
        }
        _finish(wait, Answer::Drop, {});
    }
}
