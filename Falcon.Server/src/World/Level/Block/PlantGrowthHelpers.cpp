#include "World/Level/Block/PlantGrowthHelpers.h"

#include "World/Level/Block/Block.h"
#include "World/Level/Block/BlockSupport.h"
#include "World/Level/Block/LiquidView.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/Block/Systems/RandomTickSystem.h"
#include "World/Level/LevelGen/Overworld/Feature/Decoration/DecorationSupport.h"
#include "World/Level/Level.h"

#include <vector>

namespace PlantGrowthHelpers {
    const char *AGE = "age";
    const char *AGE_BIT = "age_bit";
    const char *LEAF_SIZE = "bamboo_leaf_size";
    const char *STALK_THICKNESS = "bamboo_stalk_thickness";

    namespace {
        const Vector3i FACE_OFFSETS[] = {Vector3i(0, -1, 0), Vector3i(0, 1, 0),  Vector3i(0, 0, -1),
                                         Vector3i(0, 0, 1),  Vector3i(-1, 0, 0), Vector3i(1, 0, 0)};
    }

    Vector3i side(const Vector3i &position, int32_t face) {
        const Vector3i &offset = FACE_OFFSETS[face];
        return Vector3i(position.x + offset.x, position.y + offset.y, position.z + offset.z);
    }

    Vector3i above(const Vector3i &position) {
        return side(position, FACE_UP);
    }

    Vector3i below(const Vector3i &position) {
        return side(position, FACE_DOWN);
    }

    int32_t opposite(int32_t face) {
        return face ^ 1;
    }

    void resetAge(Level &level, const Vector3i &position, const BlockState &state) {
        level.setBlock(position, DecorationSupport::withState(state, AGE, 0), false);
    }

    bool spreadBeside(Level &level, const Vector3i &position, const Block &plant, bool overPlants,
                      ServerPlayer *player) {
        std::vector<Vector3i> open;
        for (const int32_t face: HORIZONTAL_FACES) {
            const Vector3i at = side(position, face);
            const BlockState *existing = level.peekBlockPtr(at.x, at.y, at.z);
            if (existing == nullptr || existing->mName == plant.getIdentifier())
                continue;
            const bool free = DecorationSupport::isAir(*existing)
                              || (overPlants && BlockSupport::isReplaceable(*existing)
                                  && !LiquidView(*existing).isLiquid());
            if (free && plant.canPlaceAt(level, at, FACE_UP))
                open.push_back(at);
        }
        if (open.empty())
            return false;
        return BlockChangeSystem::change(level, open[(size_t) RandomTickSystem::nextInt((int) open.size())],
                                         plant.toBlockState(), BlockChangeCause::Grow, true, player);
    }
}
