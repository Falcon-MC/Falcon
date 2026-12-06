#pragma once

#include "Core/Math/Vector3i.h"

#include <functional>
#include <string>

class BlockState;
class Level;
class ServerNetworkHandler;

// what Dimension and Block of scripts do to blocks, without the script values: plugins take the same paths
namespace ScriptBlockActions {
    // a vanilla or custom block type, the namespace given
    bool isBlockType(const std::string &identifier);

    // sets the block, tells its viewers and runs the custom block hooks of a type or state change
    bool setBlock(ServerNetworkHandler &host, Level &level, int32_t x, int32_t y, int32_t z, const BlockState &state);

    // as Block.getLightLevel (sky false) and getSkyLightLevel; -1 outside the height or in an unloaded chunk
    int32_t lightLevel(Level &level, const Vector3i &position, bool sky);

    enum class CloneMode { Copy, Force, Move };

    enum class CloneResult { Done, Overlap, Unloaded };

    // the region between the corners to the one whose lower corner is destination, block entities included;
    // copied: false skips the block
    CloneResult clone(ServerNetworkHandler &host, Level &level, const Vector3i &begin, const Vector3i &end,
                      const Vector3i &destination, CloneMode mode,
                      const std::function<bool(const BlockState &)> &copied);
}
