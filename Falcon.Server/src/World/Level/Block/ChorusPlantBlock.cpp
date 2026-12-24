#include "World/Level/Block/ChorusPlantBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/BlockQuery.h"
#include "World/Level/Block/Components/PlacementOrientation.h"
#include "World/Level/Level.h"

#include <cstdlib>

FALCON_REGISTER_BLOCK(ChorusPlantBlock, 333);

bool ChorusPlantBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:chorus_plant";
}

BlockState ChorusPlantBlock::connectedState(const BlockState &state,
                                            const std::function<const BlockState *(int)> &neighbour) {
    static const char *const properties[] = {"minecraft:connection_down",  "minecraft:connection_up",
                                             "minecraft:connection_north", "minecraft:connection_south",
                                             "minecraft:connection_west",  "minecraft:connection_east"};
    Tag states = state.mStates;
    for (int face = 0; face < 6; ++face) {
        const BlockState *other = neighbour(face);
        if (other == nullptr)
            continue;
        const bool connected = matches(other->mName) || other->mName == "minecraft:chorus_flower"
                               || (face == PlacementOrientation::FACE_DOWN && other->mName == "minecraft:end_stone");
        states.putByte(properties[face], connected ? 1 : 0);
    }
    return BlockState(state.mName, states);
}

BlockState ChorusPlantBlock::updateShape(Level &level, const Vector3i &position, const BlockState &state) const {
    return connectedState(state, [&level, &position](int face) {
        const Vector3i other = PlacementOrientation::relativePosition(position, face);
        return level.peekBlockPtr(other.x, other.y, other.z);
    });
}

// on End stone or another stem, or beside a stem that has one of them below. A stem with something both above and
// below it must not touch another one
bool ChorusPlantBlock::canSurvive(Level &level, const Vector3i &position, const BlockState &state) const {
    using namespace PlacementOrientation;
    (void) state;

    const auto isChorus = [](const BlockState &block) {
        return matches(block.mName) || block.mName == BlockNames::CHORUS_FLOWER;
    };
    const BlockState under = BlockQuery::stateAt(level, relativePosition(position, FACE_DOWN));
    const bool enclosed = under.mName != BlockNames::AIR
                          && !BlockQuery::isAirAt(level, relativePosition(position, FACE_UP));
    for (int face = FACE_NORTH; face <= FACE_EAST; ++face) {
        const Vector3i beside = relativePosition(position, face);
        const BlockState *neighbour = level.peekBlockPtr(beside.x, beside.y, beside.z);
        if (neighbour == nullptr)
            return true;
        if (!isChorus(*neighbour))
            continue;
        if (enclosed)
            return false;
        const BlockState foot = BlockQuery::stateAt(level, relativePosition(beside, FACE_DOWN));
        if (isChorus(foot) || foot.mName == BlockNames::END_STONE)
            return true;
    }
    return matches(under.mName) || under.mName == BlockNames::END_STONE;
}

bool ChorusPlantBlock::getDrops(const BlockState &state, const ItemStack &tool, int32_t fortuneLevel,
                                std::vector<BlockDrop> &drops) const {
    (void) state;
    (void) tool;
    (void) fortuneLevel;
    drops.push_back({"minecraft:chorus_fruit", rand() % 2});
    return true;
}
