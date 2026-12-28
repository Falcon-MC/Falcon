#include "Falcon/Plugin/PluginPackets.h"

#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/BlockPaletteRegistry.h"
#include "World/Level/Block/BlockState.h"
#include "World/Level/Block/ShownBlocks.h"
#include "World/Level/Chunk/SubChunk.h"
#include "World/Level/Level.h"
#include "Core/Debug/BedrockLog.h"
#include "Core/Utility/BinaryStream.h"
#include "Core/Utility/ReadOnlyBinaryStream.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/Handler/ChunkStreamHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Codec/ProtocolCodec.h"
#include "Protocol/Packets/UpdateBlockPacket.h"
#include "Protocol/Packets/UpdateSubChunkBlocksPacket.h"
#include "Falcon/Plugin/PluginEvent.h"
#include "Falcon/Plugin/PluginManager.h"

#include <exception>
#include <memory>

namespace {
    // the ten low bits of the header, a varint: read in place, most packets are none of the ones looked for
    MinecraftPacketIds packetIdOf(const std::string &data) {
        const uint32_t low = data.empty() ? 0 : (unsigned char) data[0];
        if ((low & 0x80) == 0)
            return (MinecraftPacketIds) low;
        const uint32_t high = data.size() < 2 ? 0 : (unsigned char) data[1];
        return (MinecraftPacketIds) ((low & 0x7f) | ((high & 0x07) << 7));
    }

    const BlockState *findState(ServerNetworkHandler &owner, int32_t blockId) {
        BlockState state;
        // default states and pack blocks
        if (const std::shared_ptr<BlockDefinition> known = owner.getBlockDefinitions().getDefinition(blockId))
            state = BlockState(known->getIdentifier(), known->getState());
        else if (!BlockPaletteRegistry::getInstance().findState(blockId, state))
            return nullptr;
        return SubChunk::intern(state);
    }

    // true when the client shows another block there than before
    bool followBlock(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position, uint32_t blockId,
                     uint32_t layer) {
        Level &level = owner.getLevelFor(player);
        // the client drops an update for a chunk it was not sent
        if (layer >= ShownBlocks::LAYER_COUNT || position.y < level.getMinY() || position.y > level.getMaxY()
            || !player.getSentChunks().contains(ChunkStreamHandler::packChunk(position.x >> 4, position.z >> 4)))
            return false;

        ShownBlocks &shown = player.getShownBlocks();
        const PacketCodecContext &context = owner.getCodecContext(player.getNetworkIdentifier());
        const BlockState *real = level.peekBlockPtr(position.x, position.y, position.z, (int) layer);
        // an older client knows several states as one: compared as it sees them
        if (real != nullptr
            && context.toNetworkBlockId(real->getHash()) == context.toNetworkBlockId((int32_t) blockId))
            return shown.forget(position, layer);

        const BlockState *state = findState(owner, (int32_t) blockId);
        if (state == nullptr)
            return shown.forget(position, layer);
        if (shown.find(position.x, position.y, position.z, (int) layer) == state)
            return false;

        const size_t before = shown.size();
        if (!shown.show(position, layer, state))
            return false;
        if (before != shown.size() && shown.size() == ShownBlocks::MAX_BLOCKS)
            LOG_WARN(LogAreaID::Server,
                     "%s is shown %zu blocks that are not the world's: its movement will not follow any more of them",
                     player.getName().c_str(), shown.size());
        return true;
    }
}

std::string PluginPackets::encode(uint32_t header, const std::string &payload) {
    BinaryStream stream;
    stream.putUnsignedVarInt(header);
    stream.put(payload);
    return stream.getBuffer();
}

bool PluginPackets::onReceive(PluginManager &manager, const NetworkIdentifier &id, std::string &data, bool cancelled) {
    if (!manager.hasSubscribers(FALCON_EVENT_DATA_PACKET_RECEIVE))
        return !cancelled;
    return _dispatch(manager, FALCON_EVENT_DATA_PACKET_RECEIVE, id, data, nullptr, cancelled);
}

bool PluginPackets::onSend(PluginManager &manager, const NetworkIdentifier &id, std::string &data, bool *rewritten) {
    if (!manager.hasSubscribers(FALCON_EVENT_DATA_PACKET_SEND))
        return true;
    return _dispatch(manager, FALCON_EVENT_DATA_PACKET_SEND, id, data, rewritten, false);
}

void PluginPackets::followBlocks(ServerNetworkHandler &owner, const NetworkIdentifier &id, const std::string &data,
                                 bool fromPlugin) {
    const MinecraftPacketIds packetId = packetIdOf(data);
    if (packetId != MinecraftPacketIds::UpdateBlock && packetId != MinecraftPacketIds::UpdateSubChunkBlocks)
        return;

    auto &players = owner.getPlayers();
    const auto found = players.find(id);
    // a simulated player has no client: nothing is shown to it
    if (found == players.end() || found->second.isSimulated())
        return;
    ServerPlayer &player = found->second;
    if (!fromPlugin && player.getShownBlocks().isEmpty())
        return;

    const PacketCodecContext &context = owner.getCodecContext(id);
    const std::shared_ptr<Packet> packet = context.getCodec().createPacket(packetId);
    if (packet == nullptr)
        return;
    try {
        ReadOnlyBinaryStream stream(data);
        packet->readHeader(stream);
        context.getCodec().read(*packet, stream, context);
    } catch (const std::exception &) {
        // a client can't read it either
        return;
    }

    bool nearby = false;
    const auto follow = [&](const Vector3i &position, uint32_t blockId, uint32_t layer) {
        if (!fromPlugin) {
            player.getShownBlocks().forget(position, layer);
            return;
        }
        const Vector3f center((float) position.x + 0.5f, (float) position.y + 0.5f, (float) position.z + 0.5f);
        if (followBlock(owner, player, position, blockId, layer) && BlockActionHandler::isNearPlayer(player, center))
            nearby = true;
    };
    if (packetId == MinecraftPacketIds::UpdateBlock) {
        const auto &update = static_cast<const UpdateBlockPacket &>(*packet);
        follow(update.mBlockPosition, update.mRuntimeId, update.mDataLayer);
    } else {
        const auto &update = static_cast<const UpdateSubChunkBlocksPacket &>(*packet);
        for (const BlockChangeEntry &entry: update.mStandardBlocks)
            follow(entry.mPosition, entry.mRuntimeId, 0);
        for (const BlockChangeEntry &entry: update.mExtraBlocks)
            follow(entry.mPosition, entry.mRuntimeId, 1);
    }
    // inputs sent before the block reached the client went through it: not replayed until it has it
    if (nearby)
        player.awaitMovementChange();
}

bool PluginPackets::send(ServerNetworkHandler &owner, const NetworkIdentifier &id, std::string packet) {
    if (!owner.isTransportReady())
        return false;

    // the raw send skips the outbound filter: other plugins still see this packet go out
    if (!onSend(PluginManager::getInstance(), id, packet))
        return false;
    followBlocks(owner, id, packet, true);
    owner.getNetworkHandler().send(id, packet);
    return true;
}

bool PluginPackets::_dispatch(PluginManager &manager, uint32_t type, const NetworkIdentifier &id, std::string &data,
                              bool *rewritten, bool cancelled) {
    ReadOnlyBinaryStream stream(data);
    const uint32_t header = stream.getUnsignedVarInt();
    const size_t headerSize = stream.getOffset();

    std::string payload = data.substr(headerSize);
    const std::string original = payload;

    auto &players = manager.getOwner().getPlayers();
    const auto found = players.find(id);

    PluginEvent event;
    event.mType = type;
    event.mCancellable = true;
    event.mCancelled = cancelled;
    event.mPlayer = found == players.end() ? nullptr : &found->second;
    event.mPacketId = header & 0x3ff;
    event.mPacketData = &payload;
    manager.dispatch(event);

    if (event.mCancelled)
        return false;

    if (payload != original) {
        data = encode(header, payload);
        if (rewritten != nullptr)
            *rewritten = true;
    }
    return true;
}
