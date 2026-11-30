#include "World/Level/Block/Systems/FireBlocksFetch.h"

#include "World/Level/Block/Block.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/FireBlock.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Level.h"

#include <cmath>

namespace {
    const float PLAYER_HALF_WIDTH = 0.3f;
    const float PLAYER_HEIGHT = 1.8f;
    const float AABB_EPSILON = 0.001f;
}

FireContact FireBlocksFetch::at(Level &level, const Vector3f &feet) {
    FireContact contact;
    const int32_t minX = (int32_t) std::floor(feet.x - PLAYER_HALF_WIDTH);
    const int32_t maxX = (int32_t) std::floor(feet.x + PLAYER_HALF_WIDTH);
    const int32_t minY = (int32_t) std::floor(feet.y);
    const int32_t maxY = (int32_t) std::floor(feet.y + PLAYER_HEIGHT - AABB_EPSILON);
    const int32_t minZ = (int32_t) std::floor(feet.z - PLAYER_HALF_WIDTH);
    const int32_t maxZ = (int32_t) std::floor(feet.z + PLAYER_HALF_WIDTH);

    for (int32_t x = minX; x <= maxX; ++x) {
        for (int32_t y = minY; y <= maxY; ++y) {
            for (int32_t z = minZ; z <= maxZ; ++z) {
                // unloaded chunk: no fire; a lookup would generate it on the main thread for an actor outrunning terrain
                const BlockState *state = level.peekBlockPtr(x, y, z);
                if (state == nullptr || state->mName == BlockNames::AIR
                    || dynamic_cast<const FireBlock *>(VanillaBlocks::fromState(*state)) == nullptr)
                    continue;

                return FireContact{true, state->mName == "minecraft:soul_fire" ? 2.0f : 1.0f, Vector3i(x, y, z)};
            }
        }
    }

    return contact;
}
