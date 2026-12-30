#pragma once

#include "Protocol/Packets/UpdateSubChunkBlocksPacket.h"

#include <cstdint>

class Level;
class ServerNetworkHandler;
class ServerPlayer;

// the client looks down a column for an allow or a deny block before it breaks or places anything: a deny block shown
// at the bottom of the world stops the animations the server would only take back
class SpawnDenyBlocks {
public:
    // after the terrain of that chunk: it shows the real blocks again
    static void show(ServerNetworkHandler &owner, ServerPlayer &player, int32_t chunkX, int32_t chunkZ);

    // every chunk the player has; denied false gives the real blocks back
    static void showAll(ServerNetworkHandler &owner, ServerPlayer &player, bool denied);

    // no block when none of the chunk is protected
    static UpdateSubChunkBlocksPacket blocksOf(Level &level, int32_t chunkX, int32_t chunkZ, bool denied);
};
