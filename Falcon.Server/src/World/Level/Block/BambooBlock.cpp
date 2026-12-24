#include "World/Level/Block/BambooBlock.h"
#include "World/Level/Block/BambooSaplingBlock.h"
#include "World/Level/Block/BlockRandomOffset.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/PlantGrowthHelpers.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/Block/Systems/RandomTickSystem.h"
#include "World/Level/LevelGen/Overworld/Feature/Decoration/DecorationSupport.h"
#include "World/Level/Level.h"

FALCON_REGISTER_BLOCK(BambooBlock, 314);

using namespace PlantGrowthHelpers;

namespace {
    const int32_t MAX_BAMBOO_HEIGHT = 16;
    const int32_t BAMBOO_SLOWDOWN_HEIGHT = 11;
    constexpr float THIN_STALK_WIDTH = 0.125f;
    constexpr float THICK_STALK_WIDTH = 0.1875f;
    constexpr float STALK_OFFSET_RANGE = 0.25f;
    constexpr uint32_t STALK_OFFSET_STEPS = 16;

    // where bone meal stops on this column, 12 to 16 blocks
    int32_t fertilizedHeight(const Vector3i &position) {
        const uint32_t hash = ((uint32_t) position.x * 3129871u) ^ ((uint32_t) position.z * 116129781u);
        return 12 + (int32_t) (((hash * (hash * 42317861u + 11u)) >> 24) % 5u);
    }
}

bool BambooBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:bamboo";
}

void BambooBlock::onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                               const BlockState &state) const {
    (void) owner;

    const Vector3i top = above(position);
    if (state.mStates.getBool(AGE_BIT, false) || !isInRange(level, top) || !isAirAt(level, top))
        return;

    if (RandomTickSystem::getFullLight(level, top) < BAMBOO_MIN_LIGHT)
        return;

    const int32_t height = countStalkBelow(level, position) + 1;
    if (height < MAX_BAMBOO_HEIGHT && RandomTickSystem::nextInt(3) == 0)
        grow(level, position, state, height);
}

int32_t BambooBlock::countStalkBelow(Level &level, const Vector3i &position) {
    int32_t count = 0;
    Vector3i current = below(position);
    while (count < MAX_BAMBOO_HEIGHT && matches(stateAt(level, current).mName)) {
        ++count;
        current = below(current);
    }
    return count;
}

bool BambooBlock::grow(Level &level, const Vector3i &position, const BlockState &state, int32_t height,
                       ServerPlayer *player) {
    const Vector3i underPosition = below(position);
    const Vector3i underUnderPosition = below(underPosition);
    const BlockState under = stateAt(level, underPosition);
    const BlockState underUnder = stateAt(level, underUnderPosition);

    const char *leaves = "no_leaves";
    bool shiftLeaves = false;
    if (height >= 1) {
        if (!matches(under.mName) || under.mStates.getString(LEAF_SIZE, "no_leaves") == "no_leaves") {
            leaves = "small_leaves";
        } else {
            leaves = "large_leaves";
            shiftLeaves = matches(underUnder.mName);
        }
    }

    const bool thick = state.mStates.getString(STALK_THICKNESS, "thin") == "thick" || matches(underUnder.mName);
    const bool stopped = height == MAX_BAMBOO_HEIGHT - 1
                         || (height >= BAMBOO_SLOWDOWN_HEIGHT && RandomTickSystem::nextInt(4) == 0);

    BlockState grown = VanillaBlocks::BAMBOO().toBlockState();
    grown = DecorationSupport::withState(grown, STALK_THICKNESS, thick ? "thick" : "thin");
    grown = DecorationSupport::withState(grown, LEAF_SIZE, leaves);
    grown = DecorationSupport::withState(grown, AGE_BIT, stopped ? 1 : 0);
    if (!BlockChangeSystem::allows(level, above(position), grown, BlockChangeCause::Grow, nullptr, player))
        return false;
    BlockChangeSystem::StructureBlocks blocks;

    if (shiftLeaves) {
        blocks.emplace_back(underPosition, DecorationSupport::withState(under, LEAF_SIZE, "small_leaves"));
        blocks.emplace_back(underUnderPosition, DecorationSupport::withState(underUnder, LEAF_SIZE, "no_leaves"));
    }
    blocks.emplace_back(above(position), grown);
    if (!BlockChangeSystem::prepareStructure(level, position, blocks, player))
        return false;
    BlockChangeSystem::applyStructure(level, blocks, true);
    return true;
}

// the stalk grows from the block centre towards +x and +z, then shifts with its position
bool BambooBlock::getCollisionShapeAt(const BlockState &state, const Vector3i &position, const Actor *actor,
                                      AxisAlignedBB &shape) const {
    (void) actor;
    const float width = state.mStates.getString(STALK_THICKNESS, "thin") == "thick" ? THICK_STALK_WIDTH
                                                                                    : THIN_STALK_WIDTH;
    const Vector3f offset = BlockRandomOffset::horizontal(position.x, position.z, STALK_OFFSET_RANGE,
                                                          STALK_OFFSET_STEPS);
    shape = AxisAlignedBB(0.5f + offset.x, 0.0f, 0.5f + offset.z, 0.5f + width + offset.x, 1.0f,
                          0.5f + width + offset.z);
    return true;
}

bool BambooBlock::canSurvive(Level &level, const Vector3i &position, const BlockState &state) const {
    (void) state;
    const std::string under = stateAt(level, below(position)).mName;
    return matches(under) || BambooSaplingBlock::matches(under)
           || PlantBlock::isSupported(level, position, PlantSupport::Bamboo);
}

bool BambooBlock::onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                 const BlockState &state, ServerPlayer *player, bool rapid) const {
    (void) owner;
    (void) state;
    (void) rapid;

    Vector3i top = position;
    while (isInRange(level, above(top)) && matches(stateAt(level, above(top)).mName))
        top = above(top);
    const int32_t height = countStalkBelow(level, top) + 1;
    if (height >= fertilizedHeight(position) || !isInRange(level, above(top)) || !isAirAt(level, above(top)))
        return false;
    return grow(level, top, stateAt(level, top), height, player);
}
