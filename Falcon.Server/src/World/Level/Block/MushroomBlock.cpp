#include "World/Level/Block/MushroomBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockIdentifier.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/PlantFeature.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/Block/Systems/RandomTickSystem.h"
#include "World/Level/Level.h"
#include "World/Level/LevelGen/Overworld/Feature/Decoration/DecorationSupport.h"
#include "World/Level/LevelGen/Overworld/Feature/OverworldRulePlacer.h"

FALCON_REGISTER_BLOCK(MushroomBlock, 319);

namespace {
    const float HUGE_CHANCE = 0.4f;
    const int SPREAD_CHANCE = 25;
    const int32_t CROWD_REACH = 4;
    const int32_t CROWD_LIMIT = 5;
    const int SPREAD_STEPS = 4;
    const int MAX_SPREAD_LIGHT = 12;

    // whether as many of its kind as an area holds already stand around it
    bool isCrowded(Level &level, const Vector3i &position, const std::string &name) {
        int32_t count = 0;
        for (int32_t x = -CROWD_REACH; x <= CROWD_REACH; ++x) {
            for (int32_t z = -CROWD_REACH; z <= CROWD_REACH; ++z) {
                for (int32_t y = -1; y <= 1; ++y) {
                    const BlockState *state = level.peekBlockPtr(position.x + x, position.y + y, position.z + z);
                    if (state != nullptr && state->mName == name && ++count >= CROWD_LIMIT)
                        return true;
                }
            }
        }
        return false;
    }

    // mycelium, podzol and nylium grow them in any light, other floors only in the dark
    bool growsInAnyLight(const BlockState &floor) {
        return floor.mName == BlockNames::MYCELIUM || floor.mName == BlockNames::PODZOL
               || floor.mName == BlockNames::CRIMSON_NYLIUM || floor.mName == BlockNames::WARPED_NYLIUM;
    }
}

bool MushroomBlock::matches(const std::string &identifier) {
    return BlockIdentifier::equalsAny(identifier, {"minecraft:brown_mushroom", "minecraft:red_mushroom"});
}

bool MushroomBlock::onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                   const BlockState &state, ServerPlayer *player, bool rapid) const {
    (void) owner;
    if (!PlantFeature::takes(HUGE_CHANCE, player, rapid))
        return false;

    const char *const feature = state.mName == BlockNames::BROWN_MUSHROOM ? "minecraft:huge_brown_mushroom_feature"
                                                                          : "minecraft:huge_red_mushroom_feature";
    return PlantFeature::grow(level, position, player, [&](BlockManager &blocks, std::mt19937 &random) {
        OverworldRulePlacer::placeFeature(blocks, feature, position.x, position.y, position.z, random);
    });
}

bool MushroomBlock::_canSpreadTo(Level &level, const Vector3i &position) const {
    const BlockState *state = level.peekBlockPtr(position.x, position.y, position.z);
    const BlockState *floor = level.peekBlockPtr(position.x, position.y - 1, position.z);
    return state != nullptr && floor != nullptr && DecorationSupport::isAir(*state)
           && canPlaceAt(level, position, 1)
           && (growsInAnyLight(*floor) || RandomTickSystem::getFullLight(level, position) <= MAX_SPREAD_LIGHT);
}

// wanders a few steps through the places it could stand in, then leaves one of its kind at the last
void MushroomBlock::onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                 const BlockState &state) const {
    (void) owner;
    if (RandomTickSystem::nextInt(SPREAD_CHANCE) != 0 || isCrowded(level, position, state.mName))
        return;

    const auto step = [](const Vector3i &from) {
        return Vector3i(from.x + RandomTickSystem::nextInt(3) - 1,
                        from.y + RandomTickSystem::nextInt(2) - RandomTickSystem::nextInt(2),
                        from.z + RandomTickSystem::nextInt(3) - 1);
    };
    Vector3i from = position;
    Vector3i target = step(from);
    for (int i = 0; i < SPREAD_STEPS; ++i) {
        if (_canSpreadTo(level, target))
            from = target;
        target = step(from);
    }
    if (_canSpreadTo(level, target))
        BlockChangeSystem::spread(level, position, target, state, false);
}
