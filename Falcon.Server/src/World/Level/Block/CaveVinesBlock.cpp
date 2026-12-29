#include "World/Level/Block/CaveVinesBlock.h"

#include "Core/Math/VectorMath.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/BlockSupport.h"
#include "World/Level/Block/PlantGrowthHelpers.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/Block/Systems/RandomTickSystem.h"
#include "World/Level/LevelGen/Overworld/Feature/Decoration/DecorationSupport.h"
#include "World/Level/Level.h"
#include "World/Level/Vibration/GameEvent.h"

FALCON_REGISTER_BLOCK(CaveVinesBlock, 317);

using namespace PlantGrowthHelpers;

namespace {
    const char *PLANT_AGE = "growing_plant_age";

    const int32_t MAX_PLANT_AGE = 25;
    const int32_t CAVE_VINES_GROWTH_CHANCE = 10;
    const int32_t CAVE_VINES_BERRY_PERCENT = 11;
    const char *const GLOW_BERRIES = "minecraft:glow_berries";
    const char *const PICK_SOUND = "pick_berries.cave_vines";
}

bool CaveVinesBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:cave_vines" || identifier == "minecraft:cave_vines_head_with_berries"
           || identifier == "minecraft:cave_vines_body_with_berries";
}

bool CaveVinesBlock::onInteract(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                                const BlockState &state) const {
    if (state.mName == BlockNames::CAVE_VINES)
        return false;

    Level &level = owner.getLevelFor(player);
    if (level.getGameRules().getBool("dotiledrops"))
        owner.dropItem(level, ItemActorHandler::randomPopPosition(position), owner.createItemStack(GLOW_BERRIES, 1),
                       ItemActorHandler::randomDropMotion(), ItemActorHandler::DROP_PICKUP_DELAY);
    owner.playLevelSound(level, PICK_SOUND,
                         Vector3f((float) position.x, (float) position.y, (float) position.z));
    level.postGameEvent(GameEvents::BLOCK_CHANGE, VectorMath::centerOf(position), &player);
    // the game forgets the age too: a picked tip grows on from the start
    level.setBlock(position, VanillaBlocks::CAVE_VINES().toBlockState(), false);
    return true;
}

void CaveVinesBlock::onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                  const BlockState &state) const {
    (void) owner;

    const Vector3i tip = below(position);
    const int32_t age = state.mStates.getInt(PLANT_AGE, 0);
    if (age >= MAX_PLANT_AGE || !isInRange(level, tip) || !isAirAt(level, tip))
        return;

    if (RandomTickSystem::nextInt(CAVE_VINES_GROWTH_CHANCE) != 0)
        return;

    const bool berries = RandomTickSystem::nextInt(100) < CAVE_VINES_BERRY_PERCENT;
    const BlockState grown = berries ? VanillaBlocks::CAVE_VINES_HEAD_WITH_BERRIES().toBlockState()
                                     : VanillaBlocks::CAVE_VINES().toBlockState();
    if (!BlockChangeSystem::change(level, tip, DecorationSupport::withState(grown, PLANT_AGE, age + 1),
                                   BlockChangeCause::Grow, true))
        return;

    if (state.mName == "minecraft:cave_vines_head_with_berries") {
        const BlockState body = VanillaBlocks::CAVE_VINES_BODY_WITH_BERRIES().toBlockState();
        level.setBlock(position, DecorationSupport::withState(body, PLANT_AGE, age), false);
    }
}

bool CaveVinesBlock::canSurvive(Level &level, const Vector3i &position, const BlockState &state) const {
    (void) state;
    return matches(stateAt(level, above(position)).mName) || BlockSupport::isHeldFrom(level, position, FACE_UP);
}

bool CaveVinesBlock::trimTip(Level &level, const Vector3i &position, const BlockState &state) const {
    return !matches(stateAt(level, below(position)).mName)
           && trimToAge(level, position, state, PLANT_AGE, MAX_PLANT_AGE);
}

bool CaveVinesBlock::onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                    const BlockState &state, ServerPlayer *player, bool rapid) const {
    (void) owner;
    (void) rapid;
    if (state.mName != BlockNames::CAVE_VINES)
        return false;

    const bool body = matches(stateAt(level, below(position)).mName);
    const BlockState ripe = (body ? VanillaBlocks::CAVE_VINES_BODY_WITH_BERRIES()
                                  : VanillaBlocks::CAVE_VINES_HEAD_WITH_BERRIES()).toBlockState();
    return BlockChangeSystem::change(level, position,
                                     DecorationSupport::withState(ripe, PLANT_AGE, state.mStates.getInt(PLANT_AGE, 0)),
                                     BlockChangeCause::Grow, true, player);
}
