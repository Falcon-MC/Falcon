#include "Network/Handler/NetworkHandler.h"

#include "Core/Threading/CpuCount.h"
#include "Core/Threading/ThreadName.h"
#include "Network/LoginChainVerifier.h"
#include "Network/NetherNet/NetherNetConnection.h"

#include "Core/Utility/BinaryStream.h"
#include "Core/Utility/ReadOnlyBinaryStream.h"
#include "Protocol/Codec/ProtocolCodec.h"
#include "Protocol/Packet.h"

#include <algorithm>
#include <chrono>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace {
    const unsigned MAX_IO_SHARDS = 8;
    // a single frame fits the transport's maximum decompressed batch
    constexpr size_t MAX_INBOUND_PACKET_BYTES = 8 * 1024 * 1024;
    // a client batches a tick of its packets
    constexpr size_t MAX_PACKETS_PER_BATCH = 1024;
    constexpr size_t SESSION_QUEUE_BYTES = 16 * 1024 * 1024;
    constexpr size_t SHARD_QUEUE_BYTES = 32 * 1024 * 1024;
    constexpr size_t SESSION_QUEUE_PACKETS = 1024;
    constexpr size_t SHARD_QUEUE_PACKETS = 4096;
    constexpr size_t READS_PER_CONNECTION = 64;
    constexpr size_t EVENTS_PER_PASS = 2048;
    constexpr size_t EVENTS_PER_TIME_CHECK = 32;
    constexpr std::chrono::milliseconds MAX_INBOUND_DISPATCH_TIME(9);

    bool hasRoom(const NetworkHandler::InboundUsage &usage, size_t packets, size_t bytes) {
        // one shard produces here; leave room for a full frame before reading the transport
        return usage.mPackets.load(std::memory_order_relaxed) < packets
               && usage.mBytes.load(std::memory_order_relaxed) <= bytes - MAX_INBOUND_PACKET_BYTES;
    }

    // compressible bytes per shard pass before reading again; zlib does a few tens of MB/s: a chunk burst
    // spreads over short passes, not one long pass filling the receive queues and stalling every connection
    const size_t MAX_OUTBOUND_BYTES_PER_PASS = 1024 * 1024;
    const size_t MAX_CORKED_PACKET_BYTES = 64 * 1024;
    const size_t MAX_CORKED_PACKETS = 64;
    const std::chrono::milliseconds MAX_OUTBOUND_TIME_PER_PASS(8);

    size_t ioShardCount() {
        return (size_t) std::max(1u, std::min(MAX_IO_SHARDS, CpuCount::usable() / 2));
    }
}

NetworkHandler::Connection::Connection(const NetworkIdentifier &id, std::shared_ptr<NetworkPeer> peer)
        : mId(id), mPeer(std::move(peer)) {
    mEncryptedPeer = std::make_shared<EncryptedNetworkPeer>(mPeer);
    mCompressedPeer = std::make_shared<CompressedNetworkPeer>(mEncryptedPeer);
    mBatchedPeer = std::make_shared<BatchedNetworkPeer>(mCompressedPeer, MAX_PACKETS_PER_BATCH);
}

bool NetworkHandler::Connection::enableEncryption(const EncryptionKey &key) {
    mBatchedPeer->flush();
    if (!mEncryptedPeer->enableEncryption(key))
        return false;
    // packets still buffered in the old batch belong before the handshake
    mBatchedPeer = std::make_shared<BatchedNetworkPeer>(mCompressedPeer, MAX_PACKETS_PER_BATCH);
    return true;
}

NetworkHandler::NetworkHandler(std::unique_ptr<Connector> connector) : mIoRunning(false), mConnectionCount(0) {
    const size_t shards = ioShardCount();
    for (size_t index = 0; index < shards; ++index)
        mShards.push_back(std::unique_ptr<Shard>(new Shard()));

    addConnector(std::move(connector));
}

NetworkHandler::~NetworkHandler() {
    disconnect();

    for (std::unique_ptr<Connector> &connector: mConnectors)
        connector->setCallbacks(nullptr);
}

void NetworkHandler::addConnector(std::unique_ptr<Connector> connector) {
    if (connector == nullptr)
        return;

    connector->setCallbacks(this);
    mConnectors.push_back(std::move(connector));
}

bool NetworkHandler::host(const ConnectionDefinition &definition) {
    bool hosted = false;

    for (std::unique_ptr<Connector> &connector: mConnectors) {
        if (connector->host(definition))
            hosted = true;
    }

    return hosted;
}

void NetworkHandler::disconnect() {
    stopIoThread();

    for (std::unique_ptr<Connector> &connector: mConnectors)
        connector->disconnect();

    for (std::unique_ptr<Shard> &shard: mShards) {
        shard->mConnections.clear();
        shard->mNextRead.reset();
        shard->mBacklog.clear();
    }
    mLive.clear();
    mConnectionCount.store(0);
}

void NetworkHandler::startIoThread() {
    if (mIoRunning.load())
        return;

    mIoRunning.store(true);
    for (size_t index = 0; index < mShards.size(); ++index)
        mShards[index]->mThread = std::thread(&NetworkHandler::_ioLoop, this, index);
}

void NetworkHandler::stopIoThread() {
    if (!mIoRunning.load())
        return;

    mIoRunning.store(false);

    for (std::unique_ptr<Shard> &shard: mShards) {
        if (shard->mThread.joinable())
            shard->mThread.join();
    }

    // a shard stopped after the control shard may still hold queued transport closes
    _pumpControl();

    for (std::unique_ptr<Shard> &shard: mShards)
        shard->mOutbound.close();
    mServerClosed.close();
    mInbound.close();
}

void NetworkHandler::_ioLoop(size_t shardIndex) {
    falcon::setCurrentThreadName(("Falcon-Net-" + std::to_string(shardIndex)).c_str());
    Shard &shard = *mShards[shardIndex];
    // connectors aren't thread safe: only the first shard runs them
    const bool control = shardIndex == 0;

    while (mIoRunning.load()) {
        if (control)
            _pumpControl();
        _pumpShard(shard, true);
        if (shard.mBacklog.empty())
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    if (control)
        _pumpControl();
    _pumpShard(shard, false);
}

void NetworkHandler::_pumpIo() {
    _pumpControl();
    for (std::unique_ptr<Shard> &shard: mShards)
        _pumpShard(*shard, false);
}

size_t NetworkHandler::getPendingOutboundCount() const {
    size_t pending = 0;
    for (const std::unique_ptr<Shard> &shard: mShards)
        pending += shard->mOutbound.size();
    return pending;
}

int NetworkHandler::getAveragePing(const NetworkIdentifier &id) const {
    if (mShards.empty())
        return -1;
    const Shard &shard = *mShards[NetworkIdentifier::Hasher()(id) % mShards.size()];
    std::lock_guard<std::mutex> lock(shard.mPingMutex);
    const auto found = shard.mPings.find(id);
    return found == shard.mPings.end() ? -1 : found->second;
}

bool NetworkHandler::getBatchTraits(const NetworkIdentifier &id,
                                    CompressedNetworkPeer::BatchTraits &outTraits) const {
    if (mShards.empty())
        return false;
    const Shard &shard = *mShards[NetworkIdentifier::Hasher()(id) % mShards.size()];
    std::lock_guard<std::mutex> lock(shard.mPingMutex);
    const auto found = shard.mBatchTraits.find(id);
    if (found == shard.mBatchTraits.end())
        return false;
    outTraits = found->second;
    return true;
}

NetworkHandler::Shard &NetworkHandler::_shardFor(const NetworkIdentifier &id) {
    return *mShards[NetworkIdentifier::Hasher()(id) % mShards.size()];
}

void NetworkHandler::_pushOutbound(OutboundCommand command) {
    if (mCorked.load(std::memory_order_relaxed) && std::this_thread::get_id() == mCorkThread) {
        const auto session = mOutboundSessions.find(command.mId);
        const size_t shard = session == mOutboundSessions.end()
                             ? NetworkIdentifier::Hasher()(command.mId) % mShards.size()
                             : session->second.mShard;
        // A direct send or a control command must follow this recipient's open batch.
        if (session != mOutboundSessions.end())
            session->second.mCorkedPackets = nullptr;
        mCorkedCommands[shard].push_back(std::move(command));
        return;
    }
    _shardFor(command.mId).mOutbound.push(std::move(command));
}

void NetworkHandler::cork() {
    if (mCorked.load(std::memory_order_relaxed))
        return;
    ++mCorkGeneration;
    mCorkedCommands.resize(mShards.size());
    mCorkThread = std::this_thread::get_id();
    mCorked.store(true, std::memory_order_relaxed);
}

void NetworkHandler::uncork() {
    if (!mCorked.load(std::memory_order_relaxed) || std::this_thread::get_id() != mCorkThread)
        return;
    mCorked.store(false, std::memory_order_relaxed);
    for (size_t index = 0; index < mShards.size(); ++index) {
        if (mCorkedCommands[index].empty())
            continue;
        for (const OutboundCommand &command: mCorkedCommands[index]) {
            if (command.mPackets != nullptr)
                command.mPendingBytes->fetch_add(command.mPackets->mBytes, std::memory_order_relaxed);
        }
        mShards[index]->mOutbound.pushAll(std::move(mCorkedCommands[index]));
        mCorkedCommands[index].clear();
    }
    if (mCorkedPayloads != nullptr) {
        for (auto &entry: mOutboundSessions)
            entry.second.mUnqueuedBytes = 0;
        mCorkedPayloads.reset();
    }
}

size_t NetworkHandler::getPendingOutboundBytes(const NetworkIdentifier &id) const {
    const auto it = mOutboundSessions.find(id);
    if (it == mOutboundSessions.end())
        return 0;
    return it->second.mUnqueuedBytes + it->second.mPendingBytes->load(std::memory_order_relaxed);
}

void NetworkHandler::_trackPending(OutboundCommand &command) {
    auto it = mOutboundSessions.find(command.mId);
    if (it == mOutboundSessions.end())
        return;

    command.mPendingBytes = it->second.mPendingBytes;
    command.mPendingBytes->fetch_add(_pendingSize(command), std::memory_order_relaxed);
}

void NetworkHandler::_appendCorkedPacket(const NetworkIdentifier &id, OutboundSession &session,
                                         const std::string &data,
                                         NetworkPeer::Reliability reliability, Compressibility compressibility) {
    CorkedPackets *batch = session.mCorkGeneration == mCorkGeneration ? session.mCorkedPackets : nullptr;
    if (batch == nullptr || batch->mPackets.size() == MAX_CORKED_PACKETS
        || batch->mBytes + data.size() > MAX_CORKED_PACKET_BYTES) {
        OutboundCommand command;
        command.mId = id;
        command.mPendingBytes = session.mPendingBytes;
        command.mPackets = std::make_unique<CorkedPackets>();
        batch = command.mPackets.get();
        batch->mPayloads = mCorkedPayloads;
        batch->mPackets.reserve(8);
        mCorkedCommands[session.mShard].push_back(std::move(command));
        session.mCorkGeneration = mCorkGeneration;
        session.mCorkedPackets = batch;
    }

    batch->mPackets.push_back({&data, reliability, compressibility});
    batch->mBytes += data.size();
    session.mUnqueuedBytes += data.size();
}

size_t NetworkHandler::_pendingSize(const OutboundCommand &command) {
    if (command.mPackets != nullptr)
        return command.mPackets->mBytes;
    if (command.mEncoded != nullptr)
        return command.mEncoded->size();
    return command.mShared != nullptr ? command.mShared->getPacketSize() : command.mData.size();
}

void NetworkHandler::addListener(Listener *listener) {
    if (listener != nullptr && std::find(mListeners.begin(), mListeners.end(), listener) == mListeners.end())
        mListeners.push_back(listener);
}

void NetworkHandler::removeListener(Listener *listener) {
    mListeners.erase(std::remove(mListeners.begin(), mListeners.end(), listener), mListeners.end());
}

void NetworkHandler::flush(const NetworkIdentifier &id) {
    OutboundCommand command;
    command.mKind = OutboundCommand::Kind::Flush;
    command.mId = id;
    _pushOutbound(std::move(command));
}

void NetworkHandler::enableCompression(const NetworkIdentifier &id,
                                       CompressedNetworkPeer::CompressionAlgorithm algorithm,
                                       unsigned short threshold) {
    OutboundCommand command;
    command.mKind = OutboundCommand::Kind::EnableCompression;
    command.mId = id;
    command.mAlgorithm = algorithm;
    command.mThreshold = threshold;
    _pushOutbound(std::move(command));
}

void NetworkHandler::enableEncryption(const NetworkIdentifier &id, const EncryptionKey &key,
                                      const std::string &loginPublicKey) {
    OutboundCommand command;
    command.mKind = OutboundCommand::Kind::EnableEncryption;
    command.mId = id;
    command.mEncryptionKey = key;
    command.mData = loginPublicKey;
    _pushOutbound(std::move(command));
}

void NetworkHandler::closeConnection(const NetworkIdentifier &id) {
    OutboundCommand command;
    command.mKind = OutboundCommand::Kind::Close;
    command.mId = id;
    _pushOutbound(std::move(command));
}

NetworkPeer::Reliability NetworkHandler::_toPeerReliability(const Packet &packet) {
    switch (packet.mReliability) {
        case Packet::Reliability::Reliable:
            return NetworkPeer::Reliability::Reliable;
        case Packet::Reliability::Unreliable:
            return NetworkPeer::Reliability::Unreliable;
        case Packet::Reliability::UnreliableSequenced:
            return NetworkPeer::Reliability::UnreliableSequenced;
        default:
            return NetworkPeer::Reliability::ReliableOrdered;
    }
}

Compressibility NetworkHandler::_toPeerCompressibility(const Packet &packet) {
    return packet.mCompressible == Packet::Compressibility::Incompressible ? Compressibility::Incompressible
                                                                           : Compressibility::Compressible;
}

void NetworkHandler::addLocalSession(const NetworkIdentifier &id) {
    std::lock_guard<std::mutex> lock(mLocalSessionsMutex);
    if (mLocalSessions.insert(id).second)
        mLocalSessionCount.fetch_add(1);
}

void NetworkHandler::removeLocalSession(const NetworkIdentifier &id) {
    std::lock_guard<std::mutex> lock(mLocalSessionsMutex);
    if (mLocalSessions.erase(id) != 0)
        mLocalSessionCount.fetch_sub(1);
}

bool NetworkHandler::isLocalSession(const NetworkIdentifier &id) const {
    if (mLocalSessionCount.load() == 0)
        return false;
    std::lock_guard<std::mutex> lock(mLocalSessionsMutex);
    return mLocalSessions.count(id) != 0;
}

void NetworkHandler::send(const NetworkIdentifier &id, const Packet &packet, const PacketCodecContext &context) {
    if (isLocalSession(id))
        return;
    const PacketCodecContext *own = mContextResolver ? mContextResolver(id) : nullptr;
    const PacketCodecContext &session = own != nullptr ? *own : context;
    if (!session.getCodec().supports(packet.getId()))
        return;
    if (mSendHook && !mSendHook({id}, packet.getId()))
        return;

    // reused across calls: reset() keeps the buffer capacity, one allocation serves every send
    static thread_local BinaryStream stream;
    stream.reset();
    packet.writeWithHeader(stream, session);

    const std::shared_ptr<const OutboundFilter> filter = _outboundFilter();
    if (filter == nullptr) {
        _queueData(id, stream.getBuffer(), _toPeerReliability(packet), _toPeerCompressibility(packet));
        return;
    }

    std::string data = stream.getBuffer();
    if (!(*filter)(id, data))
        return;

    _queueData(id, data, _toPeerReliability(packet), _toPeerCompressibility(packet));
}

NetworkHandler::OutboundSession *NetworkHandler::_findBroadcastSession(const NetworkIdentifier &id, bool corked) {
    if (!corked || id.getType() != NetworkIdentifier::Type::NetherNet) {
        const auto session = mOutboundSessions.find(id);
        return session == mOutboundSessions.end() ? nullptr : &session->second;
    }

    // The connection number picks a slot. Peers can reuse the same number, so check the full identity.
    BroadcastSession &cached = mBroadcastSessions[id.getConnectionID() % mBroadcastSessions.size()];
    if (cached.mId != nullptr && *cached.mId == id)
        return cached.mSession;

    const auto session = mOutboundSessions.find(id);
    if (session == mOutboundSessions.end())
        return nullptr;

    cached = {&session->first, &session->second};
    return cached.mSession;
}

template <typename Recipients>
void NetworkHandler::_sendToMany(const Recipients &ids, const Packet &packet, const PacketCodecContext &context) {
    // same-protocol sessions share a codec context: most recipients reuse one encoding
    std::vector<std::pair<const PacketCodecContext *, std::shared_ptr<const std::string>>> encoded;
    // corked, the commands go straight where they wait
    const bool corked = mCorked.load(std::memory_order_relaxed) && std::this_thread::get_id() == mCorkThread;
    std::vector<std::vector<OutboundCommand>> uncorked(corked ? 0 : mShards.size());
    std::vector<std::vector<OutboundCommand>> &commands = corked ? mCorkedCommands : uncorked;
    const MinecraftPacketIds packetId = packet.getId();
    const NetworkPeer::Reliability reliability = _toPeerReliability(packet);
    const Compressibility compressibility = _toPeerCompressibility(packet);
    const std::shared_ptr<const OutboundFilter> filter = _outboundFilter();

    for (const NetworkIdentifier &id: ids) {
        if (isLocalSession(id))
            continue;
        OutboundSession *target = _findBroadcastSession(id, corked);
        const PacketCodecContext *own = target != nullptr ? target->mCodecContext : nullptr;
        if (own == nullptr && mContextResolver)
            own = mContextResolver(id);
        const PacketCodecContext &session = own != nullptr ? *own : context;

        auto encoding = std::find_if(encoded.begin(), encoded.end(),
                                     [&](const auto &entry) { return entry.first == &session; });
        if (encoding == encoded.end()) {
            std::shared_ptr<const std::string> payload;
            if (session.getCodec().supports(packetId)) {
                // reused across broadcasts: reset() keeps the buffer capacity
                static thread_local BinaryStream stream;
                stream.reset();
                packet.writeWithHeader(stream, session);
                payload = std::make_shared<const std::string>(stream.getBuffer());
                if (corked) {
                    if (mCorkedPayloads == nullptr)
                        mCorkedPayloads = std::make_shared<CorkedPackets::Payloads>();
                    mCorkedPayloads->push_back(payload);
                }
            }
            encoded.emplace_back(&session, std::move(payload));
            encoding = std::prev(encoded.end());
        }
        const std::shared_ptr<const std::string> &data = encoding->second;
        if (data == nullptr)
            continue;

        if (corked && filter == nullptr && target != nullptr) {
            _appendCorkedPacket(id, *target, *data, reliability, compressibility);
            continue;
        }

        OutboundCommand command;
        command.mKind = OutboundCommand::Kind::Data;
        command.mId = id;
        if (filter != nullptr) {
            command.mData = *data;
            if (!(*filter)(id, command.mData))
                continue;
        } else {
            command.mEncoded = data;
        }

        command.mReliability = reliability;
        command.mCompressibility = compressibility;
        _trackPending(command);
        if (corked)
            _pushOutbound(std::move(command));
        else
            commands[NetworkIdentifier::Hasher()(id) % mShards.size()].push_back(std::move(command));
    }

    if (corked)
        return;

    for (size_t index = 0; index < mShards.size(); ++index)
        mShards[index]->mOutbound.pushAll(std::move(commands[index]));
}

void NetworkHandler::sendToMany(const std::vector<NetworkIdentifier> &ids, const Packet &packet,
                                const PacketCodecContext &context) {
    if (mSendHook && !ids.empty() && !mSendHook(ids, packet.getId()))
        return;
    _sendToMany(ids, packet, context);
}

void NetworkHandler::sendToMany(std::span<const std::reference_wrapper<const NetworkIdentifier>> ids,
                                const Packet &packet, const PacketCodecContext &context) {
    // a hook or filter can change the game state while handling a packet
    if (mSendHook || hasOutboundFilter()) {
        std::vector<NetworkIdentifier> owned(ids.begin(), ids.end());
        sendToMany(owned, packet, context);
        return;
    }

    _sendToMany(ids, packet, context);
}

bool NetworkHandler::sendCorkedToMany(std::span<const std::reference_wrapper<const NetworkIdentifier>> ids,
                                     std::span<const BroadcastPacket> packets, const PacketCodecContext &context) {
    const bool corked = mCorked.load(std::memory_order_relaxed) && std::this_thread::get_id() == mCorkThread;
    if (!corked || mSendHook || hasOutboundFilter())
        return false;

    std::vector<std::pair<const PacketCodecContext *, std::vector<CorkedPackets::Packet>>> encoded;
    for (const NetworkIdentifier &id: ids) {
        if (isLocalSession(id))
            continue;
        OutboundSession *target = _findBroadcastSession(id, corked);
        if (target == nullptr) {
            for (const BroadcastPacket &packet: packets) {
                if (packet.mExcept == nullptr || id != *packet.mExcept)
                    send(id, packet.mPacket, context);
            }
            continue;
        }

        const PacketCodecContext *own = target->mCodecContext;
        if (own == nullptr && mContextResolver)
            own = mContextResolver(id);
        const PacketCodecContext &session = own != nullptr ? *own : context;
        auto encoding = std::find_if(encoded.begin(), encoded.end(),
                                     [&](const auto &entry) { return entry.first == &session; });
        if (encoding == encoded.end()) {
            auto &frames = encoded.emplace_back(&session, std::vector<CorkedPackets::Packet>{}).second;
            frames.reserve(packets.size());
            for (const BroadcastPacket &packet: packets) {
                const std::string *payload = nullptr;
                if (session.getCodec().supports(packet.mPacket.getId())) {
                    BinaryStream stream;
                    packet.mPacket.writeWithHeader(stream, session);
                    if (mCorkedPayloads == nullptr)
                        mCorkedPayloads = std::make_shared<CorkedPackets::Payloads>();
                    payload = mCorkedPayloads->emplace_back(
                            std::make_shared<const std::string>(stream.getBuffer())).get();
                }
                frames.push_back({payload, _toPeerReliability(packet.mPacket),
                                  _toPeerCompressibility(packet.mPacket)});
            }
            encoding = std::prev(encoded.end());
        }

        for (size_t index = 0; index < packets.size(); ++index) {
            const CorkedPackets::Packet &frame = encoding->second[index];
            const NetworkIdentifier *except = packets[index].mExcept;
            if (frame.mData != nullptr && (except == nullptr || id != *except))
                _appendCorkedPacket(id, *target, *frame.mData, frame.mReliability, frame.mCompressibility);
        }
    }
    return true;
}

void NetworkHandler::setOutboundFilter(OutboundFilter filter) {
    std::lock_guard<std::mutex> lock(mOutboundFilterMutex);
    mOutboundFilter = filter ? std::make_shared<const OutboundFilter>(std::move(filter)) : nullptr;
    mHasOutboundFilter.store(mOutboundFilter != nullptr, std::memory_order_release);
}

std::shared_ptr<const NetworkHandler::OutboundFilter> NetworkHandler::_outboundFilter() const {
    if (!hasOutboundFilter())
        return nullptr;
    std::lock_guard<std::mutex> lock(mOutboundFilterMutex);
    return mOutboundFilter;
}

void NetworkHandler::setSendHook(SendHook hook) {
    mSendHook = std::move(hook);
}

bool NetworkHandler::_allowRaw(const std::vector<NetworkIdentifier> &ids, const std::string &data) {
    if (!mSendHook || ids.empty() || data.empty())
        return true;
    try {
        ReadOnlyBinaryStream stream(data);
        unsigned char senderSubId;
        unsigned char clientSubId;
        return mSendHook(ids, Packet::peekId(stream, senderSubId, clientSubId));
    } catch (const std::exception &) {
        return true;
    }
}

void NetworkHandler::setContextResolver(ContextResolver resolver) {
    mContextResolver = std::move(resolver);
    for (auto &entry: mOutboundSessions)
        entry.second.mCodecContext = nullptr;
}

void NetworkHandler::setSessionCodecContext(const NetworkIdentifier &id, const PacketCodecContext *context) {
    const auto target = mOutboundSessions.find(id);
    if (target != mOutboundSessions.end())
        target->second.mCodecContext = context;
}

void NetworkHandler::send(const NetworkIdentifier &id, const std::string &data, NetworkPeer::Reliability reliability,
                          Compressibility compressibility) {
    if (isLocalSession(id) || (mSendHook && !_allowRaw({id}, data)))
        return;
    _queueData(id, data, reliability, compressibility);
}

void NetworkHandler::_queueData(const NetworkIdentifier &id, const std::string &data,
                                NetworkPeer::Reliability reliability, Compressibility compressibility) {
    OutboundCommand command;
    command.mKind = OutboundCommand::Kind::Data;
    command.mId = id;
    command.mData = data;
    command.mReliability = reliability;
    command.mCompressibility = compressibility;
    _trackPending(command);
    _pushOutbound(std::move(command));
}

void NetworkHandler::sendShared(const NetworkIdentifier &id, const std::shared_ptr<const SharedPacket> &packet,
                                NetworkPeer::Reliability reliability) {
    if (packet == nullptr || isLocalSession(id) || (mSendHook && !_allowRaw({id}, packet->getPacket())))
        return;

    // a filter may rewrite the bytes: that copy can't be shared
    if (const std::shared_ptr<const OutboundFilter> filter = _outboundFilter()) {
        std::string data = packet->getPacket();
        if ((*filter)(id, data))
            _queueData(id, data, reliability, Compressibility::Compressible);
        return;
    }

    OutboundCommand command;
    command.mKind = OutboundCommand::Kind::Data;
    command.mId = id;
    command.mShared = packet;
    command.mReliability = reliability;
    _trackPending(command);
    _pushOutbound(std::move(command));
}

void NetworkHandler::sendToAll(const std::string &data, NetworkPeer::Reliability reliability,
                               Compressibility compressibility) {
    if (mSendHook) {
        std::vector<NetworkIdentifier> ids;
        for (const auto &entry: mOutboundSessions)
            ids.push_back(entry.first);
        if (!_allowRaw(ids, data))
            return;
    }
    const bool corked = mCorked.load(std::memory_order_relaxed) && std::this_thread::get_id() == mCorkThread;
    if (corked)
        ++mCorkGeneration;
    for (size_t index = 0; index < mShards.size(); ++index) {
        OutboundCommand command;
        command.mKind = OutboundCommand::Kind::Data;
        command.mData = data;
        command.mBroadcast = true;
        command.mReliability = reliability;
        command.mCompressibility = compressibility;
        if (corked)
            mCorkedCommands[index].push_back(std::move(command));
        else
            mShards[index]->mOutbound.push(std::move(command));
    }
}

void NetworkHandler::_applyOutbound(Shard &shard, OutboundCommand &command) {
    if (command.mKind == OutboundCommand::Kind::Data) {
        if (command.mBroadcast) {
            for (auto &entry: shard.mConnections)
                entry.second->getBatchedPeer()->sendPacket(command.mData, command.mReliability,
                                                           command.mCompressibility);
            return;
        }

        auto it = shard.mConnections.find(command.mId);
        if (it == shard.mConnections.end())
            return;

        if (command.mPackets != nullptr) {
            for (const CorkedPackets::Packet &packet: command.mPackets->mPackets)
                it->second->getBatchedPeer()->sendPacket(*packet.mData, packet.mReliability, packet.mCompressibility);
        } else if (command.mShared != nullptr)
            it->second->getBatchedPeer()->sendShared(*command.mShared, command.mReliability);
        else if (command.mEncoded != nullptr)
            it->second->getBatchedPeer()->sendPacket(*command.mEncoded, command.mReliability,
                                                     command.mCompressibility);
        else
            it->second->getBatchedPeer()->sendPacket(command.mData, command.mReliability, command.mCompressibility);
        return;
    }

    if (command.mKind == OutboundCommand::Kind::Adopt) {
        shard.mConnections[command.mId] = std::move(command.mConnection);

        // reported by the shard: the game sees the connection before its data, and replies queue behind the adoption
        InboundEvent event;
        event.mKind = InboundEvent::Kind::Opened;
        event.mId = command.mId;
        event.mMtuSize = command.mMtuSize;
        mInbound.push(std::move(event));
        return;
    }

    auto it = shard.mConnections.find(command.mId);
    if (it == shard.mConnections.end())
        return;
    Connection *connection = it->second.get();

    if (command.mKind == OutboundCommand::Kind::Close || command.mKind == OutboundCommand::Kind::Remove) {
        shard.mConnections.erase(it);
        {
            std::lock_guard<std::mutex> lock(shard.mPingMutex);
            shard.mPings.erase(command.mId);
            shard.mBatchTraits.erase(command.mId);
        }

        InboundEvent event;
        event.mKind = InboundEvent::Kind::Closed;
        event.mId = command.mId;
        if (command.mKind == OutboundCommand::Kind::Close) {
            event.mReason = DisconnectFailReason::ConnectionRefused;
            mServerClosed.push(command.mId);
        } else {
            event.mReason = command.mReason;
            event.mData = command.mData;
        }
        mInbound.push(std::move(event));
        return;
    }

    if (command.mKind == OutboundCommand::Kind::Flush)
        connection->getBatchedPeer()->flush();
    else if (command.mKind == OutboundCommand::Kind::EnableEncryption) {
        if (!connection->enableEncryption(command.mEncryptionKey)) {
            _reportFailure(*connection);
            return;
        }
        InboundEvent event;
        event.mKind = InboundEvent::Kind::EncryptionEnabled;
        event.mId = command.mId;
        event.mUsesAccountKey = connection->getEncryptedPeer()->isEncryptionEnabled();
        // NetherNet uses DTLS: its certificate fingerprints can also be signed by the login key
        if (const auto *nether = dynamic_cast<nethernet::Connection *>(connection->getPeer()))
            event.mUsesAccountKey = LoginChainVerifier::verifiesTransportOffer(nether->getRemoteOffer(), command.mData);
        mInbound.push(std::move(event));
    } else
        connection->getCompressedPeer()->enableCompression(command.mAlgorithm, command.mThreshold);
}

void NetworkHandler::_pumpControl() {
    for (std::unique_ptr<Connector> &connector: mConnectors)
        connector->runEvents();

    for (const NetworkIdentifier &id: mServerClosed.drain()) {
        mLive.erase(id);
        mConnectionCount.store(mLive.size());
        for (std::unique_ptr<Connector> &connector: mConnectors) {
            if (connector->closeConnection(id))
                break;
        }
    }
}

void NetworkHandler::_pumpShard(Shard &shard, bool bounded) {
    std::string data;

    auto next = shard.mNextRead ? shard.mConnections.find(*shard.mNextRead) : shard.mConnections.begin();
    if (next == shard.mConnections.end())
        next = shard.mConnections.begin();
    const NetworkIdentifier *waiting = nullptr;

    // When the shard fills, give the first waiting peer the next turn. Each peer still reads in wire order.
    for (size_t remaining = shard.mConnections.size(); remaining != 0; --remaining) {
        auto &entry = *next++;
        if (next == shard.mConnections.end())
            next = shard.mConnections.begin();
        if (entry.second->isFailureReported())
            continue;
        NetworkPeer *peer = entry.second->getBatchedPeer();
        const auto &usage = entry.second->inboundUsage();
        bool failed = false;

        // a transport can throw for one connection (data channel closing mid-send): drop it, not the server
        try {
            for (size_t count = 0; count < READS_PER_CONNECTION
                                   && hasRoom(*usage, SESSION_QUEUE_PACKETS, SESSION_QUEUE_BYTES); ++count) {
                if (!hasRoom(shard.mInboundUsage, SHARD_QUEUE_PACKETS, SHARD_QUEUE_BYTES)) {
                    if (waiting == nullptr)
                        waiting = count == 0 ? &entry.first : &next->first;
                    break;
                }
                if (peer->receivePacket(data) != NetworkPeer::DataStatus::HasData)
                    break;
                if (data.size() > MAX_INBOUND_PACKET_BYTES) {
                    failed = true;
                    break;
                }
                usage->mPackets.fetch_add(1, std::memory_order_relaxed);
                usage->mBytes.fetch_add(data.size(), std::memory_order_relaxed);
                shard.mInboundUsage.mPackets.fetch_add(1, std::memory_order_relaxed);
                shard.mInboundUsage.mBytes.fetch_add(data.size(), std::memory_order_relaxed);
                InboundEvent event;
                event.mKind = InboundEvent::Kind::Data;
                event.mId = entry.first;
                event.mConnectionUsage = usage;
                event.mData = std::move(data);
                mInbound.push(std::move(event));
            }

            peer->update();
        } catch (const std::exception &) {
            failed = true;
        }

        if (failed || entry.second->getBatchedPeer()->hasFailed() || entry.second->getCompressedPeer()->hasFailed()
            || entry.second->getEncryptedPeer()->hasFailed())
            _reportFailure(*entry.second);
    }
    if (waiting == nullptr)
        shard.mNextRead.reset();
    else if (!shard.mNextRead || *shard.mNextRead != *waiting)
        shard.mNextRead = *waiting;

    const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    if (now >= shard.mPingRefresh) {
        shard.mPingRefresh = now + std::chrono::seconds(1);
        std::lock_guard<std::mutex> lock(shard.mPingMutex);
        for (auto &entry: shard.mConnections) {
            shard.mPings[entry.first] = entry.second->getPeer()->getNetworkStatus().mAveragePing;
            shard.mBatchTraits[entry.first] = entry.second->getCompressedPeer()->getBatchTraits();
        }
    }

    std::vector<OutboundCommand> commands = shard.mOutbound.drain();
    shard.mBacklog.insert(shard.mBacklog.end(), std::make_move_iterator(commands.begin()),
                          std::make_move_iterator(commands.end()));

    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now()
                                                           + MAX_OUTBOUND_TIME_PER_PASS;
    size_t bytes = 0;
    while (!shard.mBacklog.empty()) {
        // only data waits for the next pass; a flush and its compression/encryption switch go out together,
        // else the next pass decodes the client's answer in the old state
        if (bounded && shard.mBacklog.front().mKind == OutboundCommand::Kind::Data
            && (bytes >= MAX_OUTBOUND_BYTES_PER_PASS || std::chrono::steady_clock::now() >= deadline))
            break;

        OutboundCommand command = std::move(shard.mBacklog.front());
        shard.mBacklog.pop_front();
        // shared batches compress and send during dispatch, already covered by the time budget
        if (command.mShared == nullptr && command.mCompressibility == Compressibility::Compressible)
            bytes += command.mBroadcast ? command.mData.size() * shard.mConnections.size() : _pendingSize(command);

        if (command.mPendingBytes != nullptr)
            command.mPendingBytes->fetch_sub(_pendingSize(command), std::memory_order_relaxed);

        try {
            _applyOutbound(shard, command);
        } catch (const std::exception &) {
            auto it = shard.mConnections.find(command.mId);
            if (it != shard.mConnections.end())
                _reportFailure(*it->second);
        }
    }

    for (auto &entry: shard.mConnections) {
        try {
            entry.second->getBatchedPeer()->flush();
        } catch (const std::exception &) {
            _reportFailure(*entry.second);
        }
    }
}

void NetworkHandler::_reportFailure(Connection &connection) {
    if (connection.isFailureReported())
        return;

    connection.markFailureReported();

    InboundEvent event;
    event.mKind = InboundEvent::Kind::Failed;
    event.mId = connection.getId();
    mInbound.push(std::move(event));
}

void NetworkHandler::runEvents() {
    const bool profiling = mProfiler != nullptr;
    const bool ioRunning = mIoRunning.load();

    if (!ioRunning) {
        ProfilerScopedSection pumpSection(*mProfiler, ProfilerSection::NetworkPumpIo, profiling);
        _pumpIo();
    }

    std::vector<InboundEvent> events;
    {
        ProfilerScopedSection drainSection(*mProfiler, ProfilerSection::NetworkDrain, profiling);
        events = mInbound.drain();
    }

    const bool timeBound = ioRunning && mCorked.load(std::memory_order_relaxed)
                           && std::this_thread::get_id() == mCorkThread;
    const auto deadline = std::chrono::steady_clock::now() + MAX_INBOUND_DISPATCH_TIME;
    size_t processed = 0;
    const auto hasBudget = [&] {
        return processed < EVENTS_PER_PASS
               && (!timeBound || processed == 0 || processed % EVENTS_PER_TIME_CHECK != 0
                   || std::chrono::steady_clock::now() < deadline);
    };

    // Work left by an earlier pass keeps its place and per-connection count until dispatched.
    while (!mDeferred.empty() && hasBudget()) {
        InboundEvent event = std::move(mDeferred.front());
        mDeferred.pop_front();
        const auto count = mDeferredIds.find(event.mId);
        if (--count->second == 0)
            mDeferredIds.erase(count);
        _dispatch(event);
        ++processed;
    }
    size_t index = 0;
    // The earlier loop may have stopped on the deadline. Keep the remaining order even if the clock advances.
    if (mDeferred.empty()) {
        for (; index < events.size() && hasBudget(); ++index) {
            _dispatch(events[index]);
            ++processed;
        }
    }
    for (; index < events.size(); ++index)
        _defer(std::move(events[index]));
}

void NetworkHandler::runEventsFor(const std::function<bool(const NetworkIdentifier &)> &admit) {
    if (!mIoRunning.load())
        return;

    std::vector<InboundEvent> events = mInbound.drain();
    size_t processed = 0;
    for (InboundEvent &event: events) {
        if (processed == EVENTS_PER_PASS || mDeferredIds.count(event.mId) != 0 || !admit(event.mId)) {
            _defer(std::move(event));
            continue;
        }

        _dispatch(event);
        ++processed;
    }
}

void NetworkHandler::_defer(InboundEvent &&event) {
    ++mDeferredIds[event.mId];
    mDeferred.push_back(std::move(event));
}

void NetworkHandler::_dispatch(InboundEvent &event) {
    const bool profiling = mProfiler != nullptr;

    switch (event.mKind) {
        case InboundEvent::Kind::Opened: {
            ProfilerScopedSection section(*mProfiler, ProfilerSection::NetworkConnection, profiling);
            OutboundSession session;
            session.mShard = NetworkIdentifier::Hasher()(event.mId) % mShards.size();
            mOutboundSessions.insert_or_assign(event.mId, std::move(session));
            for (Listener *listener: mListeners)
                listener->onNewIncomingConnection(event.mId, event.mMtuSize);
            break;
        }

        case InboundEvent::Kind::Closed: {
            ProfilerScopedSection section(*mProfiler, ProfilerSection::NetworkConnection, profiling);
            for (Listener *listener: mListeners)
                listener->onConnectionClosed(event.mId, event.mReason, event.mData);
            if (event.mId.getType() == NetworkIdentifier::Type::NetherNet) {
                BroadcastSession &cached = mBroadcastSessions[event.mId.getConnectionID() % mBroadcastSessions.size()];
                if (cached.mId != nullptr && *cached.mId == event.mId)
                    cached = {};
            }
            mOutboundSessions.erase(event.mId);
            break;
        }

        case InboundEvent::Kind::EncryptionEnabled:
            for (Listener *listener: mListeners)
                listener->onEncryptionEnabled(event.mId, event.mUsesAccountKey);
            break;

        case InboundEvent::Kind::Failed: {
            ProfilerScopedSection section(*mProfiler, ProfilerSection::NetworkConnection, profiling);
            for (Listener *listener: mListeners)
                listener->onConnectionFailed(event.mId);
            break;
        }

        default: {
            std::string data = std::move(event.mData);
            InboundUsage &shard = _shardFor(event.mId).mInboundUsage;
            event.mConnectionUsage->mPackets.fetch_sub(1, std::memory_order_relaxed);
            event.mConnectionUsage->mBytes.fetch_sub(data.size(), std::memory_order_relaxed);
            shard.mPackets.fetch_sub(1, std::memory_order_relaxed);
            shard.mBytes.fetch_sub(data.size(), std::memory_order_relaxed);
            for (Listener *listener: mListeners)
                listener->onDataReceived(event.mId, data);
            break;
        }
    }
}

bool NetworkHandler::onValidateIncomingConnection(const NetworkIdentifier &id) {
    for (Listener *listener: mListeners) {
        if (!listener->onValidateIncomingConnection(id))
            return false;
    }

    return true;
}

void NetworkHandler::onNewIncomingConnection(const NetworkIdentifier &id, std::shared_ptr<NetworkPeer> peer) {
    const uint16_t mtuSize = peer != nullptr ? peer->getMtuSize() : 0;
    mLive.insert(id);
    mConnectionCount.store(mLive.size());

    OutboundCommand adopt;
    adopt.mKind = OutboundCommand::Kind::Adopt;
    adopt.mId = id;
    adopt.mMtuSize = mtuSize;
    adopt.mConnection = std::unique_ptr<Connection>(new Connection(id, std::move(peer)));
    _pushOutbound(std::move(adopt));
}

void NetworkHandler::onConnectionClosed(const NetworkIdentifier &id, DisconnectFailReason reason,
                                        const std::string &message) {
    if (mLive.erase(id) == 0)
        return;

    mConnectionCount.store(mLive.size());

    // reported once the shard dropped the connection: no data follows the event
    OutboundCommand remove;
    remove.mKind = OutboundCommand::Kind::Remove;
    remove.mId = id;
    remove.mReason = reason;
    remove.mData = message;
    _pushOutbound(std::move(remove));
}
