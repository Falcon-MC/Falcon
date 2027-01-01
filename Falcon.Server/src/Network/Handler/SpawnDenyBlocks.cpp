#include "Network/Handler/SpawnDenyBlocks.h"

#include "Network/Handler/ChunkStreamHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/UpdateBlockPacket.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/BlockShape.h"
#include "World/Level/Block/BlockState.h"
#include "World/Level/Level.h"
#include "Server/PlayerAccess.h"

#include <vector>

void SpawnDenyBlocks::show(ServerNetworkHandler &owner, ServerPlayer &player, int32_t chunkX, int32_t chunkZ) {
    if (PlayerAccess::ignoresSpawnProtection(owner, player) || player.isSimulated())
        return;

    const UpdateSubChunkBlocksPacket packet = blocksOf(owner.getLevelFor(player), chunkX, chunkZ, true);
    if (!packet.mStandardBlocks.empty())
        owner.sendPacketTo(player.getNetworkIdentifier(), packet);
}

void SpawnDenyBlocks::showAll(ServerNetworkHandler &owner, ServerPlayer &player, bool denied) {
    if (player.isSimulated())
        return;

    Level &level = owner.getLevelFor(player);
    for (const int64_t column: player.getSentChunks()) {
        const UpdateSubChunkBlocksPacket packet = blocksOf(level, ChunkStreamHandler::unpackChunkX(column),
                                                           ChunkStreamHandler::unpackChunkZ(column), denied);
        if (!packet.mStandardBlocks.empty())
            owner.sendPacketTo(player.getNetworkIdentifier(), packet);
    }
}

UpdateSubChunkBlocksPacket SpawnDenyBlocks::blocksOf(Level &level, int32_t chunkX, int32_t chunkZ, bool denied) {
    static const uint32_t deny = (uint32_t) BlockState("minecraft:deny").getHash();
    const int32_t bottom = level.getMinY();

    UpdateSubChunkBlocksPacket packet;
    packet.mPosition = Vector3i(chunkX * 16, bottom, chunkZ * 16);
    for (int32_t x = chunkX * 16; x < chunkX * 16 + 16; ++x) {
        for (int32_t z = chunkZ * 16; z < chunkZ * 16 + 16; ++z) {
            const Vector3i position(x, bottom, z);
            if (!level.isSpawnProtected(position))
                continue;
            // only in place of a full block: over the void it would be a floor the server does not have
            const BlockState *real = level.peekBlockPtr(x, bottom, z);
            if (real == nullptr || !BlockShape::isFullCube(*real))
                continue;

            BlockChangeEntry entry;
            entry.mPosition = position;
            entry.mRuntimeId = denied ? deny : (uint32_t) real->getHash();
            entry.mUpdateFlags = UpdateBlockPacket::Flag::All;
            packet.mStandardBlocks.push_back(entry);
        }
    }
    return packet;
}
