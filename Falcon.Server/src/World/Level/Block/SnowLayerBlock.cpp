#include "World/Level/Block/SnowLayerBlock.h"

#include "Network/Handler/BlockActionHandler.h"
#include "Protocol/Types/ItemStack.h"
#include "World/Actor/Actor.h"
#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockMaterial.h"
#include "World/Level/Block/BlockPrecipitation.h"
#include "World/Level/Block/Components/PlacementOrientation.h"
#include "World/Level/Block/FenceBlock.h"
#include "World/Level/Block/PlacementHelpers.h"
#include "World/Level/Block/SlabBlock.h"
#include "World/Level/Block/StairsBlock.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/Block/Systems/FallingBlockSystem.h"
#include "World/Level/Block/Systems/PrecipitationSystem.h"
#include "World/Level/Block/Systems/RandomTickSystem.h"
#include "World/Level/Block/ThinFenceBlock.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Block/WaterBlock.h"
#include "World/Level/Level.h"
#include "World/Level/Block/BlockNames.h"

#include <algorithm>

FALCON_REGISTER_BLOCK(SnowLayerBlock, 340);

using namespace PlacementHelpers;

namespace {
    const int SNOW_LAYER_MAX_HEIGHT = 7;
    const int SNOW_MELT_LIGHT_LEVEL = 12;
    const char *SNOW_LAYER_HEIGHT = "height";
    // the weather melts a layer on 1 random tick in 16, in a light above 11 unless the biome is warm
    const int WEATHER_MELT_CHANCE = 16;
    const int WEATHER_MELT_LIGHT_LEVEL = 11;
    const int SNOW_BLOCK_LAYERS = 8;

    int heightOf(const BlockState &state) {
        return state.mStates.getInt(SNOW_LAYER_HEIGHT, 0);
    }

    bool isSnowLayer(const BlockState &state) {
        return VanillaBlocks::getAs<SnowLayerBlock>(state.mName) != nullptr;
    }

    bool isFullLayer(const BlockState &state) {
        return isSnowLayer(state) && heightOf(state) >= SNOW_LAYER_MAX_HEIGHT;
    }

    // what a falling block may fall into, a block holding snow in its space, a layer, or leaves
    bool canFallOnto(Level &level, const Vector3i &below, const BlockState &support) {
        if (BlockPrecipitation::isSnowloggable(support) || isSnowLayer(support)
            || FallingBlockSystem::canFallInto(level, below))
            return true;

        BlockMaterialType material;
        if (!BlockMaterial::find(support, material))
            return false;
        return material == BlockMaterialType::Air || material == BlockMaterialType::Plant
               || material == BlockMaterialType::Leaves || material == BlockMaterialType::StructureVoid
               || (BlockMaterial::flagsOf(material) & BlockMaterial::FLAG_LIQUID) != 0;
    }

    // the game moves the layer only over air, water, a layer that isn't full or a block holding snow in its space
    bool isLostSupport(const BlockState &support) {
        BlockMaterialType material;
        if (BlockMaterial::find(support, material)
            && (material == BlockMaterialType::Air || material == BlockMaterialType::Water))
            return true;
        return (isSnowLayer(support) && !isFullLayer(support)) || BlockPrecipitation::isSnowloggable(support);
    }

    // the layers stacked from the block down, a snow block counting 8: the game looks `blocks` blocks further down
    // at most
    int snowDepth(Level &level, Vector3i position, int blocks) {
        int depth = 0;
        for (int block = 0; block <= blocks; ++block, --position.y) {
            const BlockState *state = level.peekBlockPtr(position.x, position.y, position.z);
            if (state != nullptr && isSnowLayer(*state))
                depth += heightOf(*state) + 1;
            else if (state != nullptr && state->mName == BlockNames::SNOW)
                depth += SNOW_BLOCK_LAYERS;
            else
                break;
        }
        return depth;
    }

    // the weather melts snow above the biome's snow_accumulation minimum where it isn't snowing, or in a warm biome
    bool meltsInWeather(Level &level, const Vector3i &position) {
        if (!level.getGameRules().getBool("doweathercycle") || RandomTickSystem::nextInt(WEATHER_MELT_CHANCE) != 0)
            return false;

        const bool warm = PrecipitationSystem::isWarm(level, position);
        if (!warm
            && (PrecipitationSystem::isSnowingOn(level, position)
                || RandomTickSystem::getFullLight(level, position) <= WEATHER_MELT_LIGHT_LEVEL))
            return false;

        const int minimum = PrecipitationSystem::getSnowAccumulationMinimum(level, position);
        return minimum <= 0 || snowDepth(level, position, minimum + 1) > minimum;
    }

    // true when the layer melted away: the plant it covered takes its place again
    bool melt(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const BlockState &state,
              int layers) {
        if (layers <= 0)
            return false;

        const int height = heightOf(state);
        if (layers <= height) {
            Tag states = state.mStates;
            states.putInt(SNOW_LAYER_HEIGHT, height - layers);
            BlockChangeSystem::change(level, position, BlockState(state.mName, states), BlockChangeCause::Fade, true);
            return false;
        }

        const BlockState covered = level.getBlockStateAtLayer(position.x, position.y, position.z, 1);
        if (!BlockChangeSystem::change(level, position, covered, BlockChangeCause::Fade, true))
            return false;
        if (covered.mName != BlockNames::AIR) {
            const BlockState air(BlockNames::AIR);
            level.setBlockStateAtLayer(position.x, position.y, position.z, 1, air);
            BlockActionHandler::broadcastBlockUpdate(owner, level, position, air, 1);
        }
        return true;
    }

    void fallIfUnsupported(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                           const BlockState &state, const BlockState &support) {
        if (!isLostSupport(support))
            return;

        // the plant the layer covers breaks with its drops; the layer falls alone
        const BlockState covered = level.getBlockStateAtLayer(position.x, position.y, position.z, 1);
        if (covered.mName != BlockNames::AIR && !WaterBlock::matches(covered.mName)) {
            const BlockState air(BlockNames::AIR);
            level.setBlockStateAtLayer(position.x, position.y, position.z, 1, air);
            BlockActionHandler::broadcastBlockUpdate(owner, level, position, air, 1);
            if (level.getGameRules().getBool("dotiledrops"))
                BlockActionHandler::spawnBlockDrops(owner, level, position, covered, ItemStack::air());
        }
        FallingBlockSystem::spawnFallingBlock(owner, level, position, state);
    }

    // where the game lets a landing layer stay: an empty block, a layer that isn't full or a plant the snow covers,
    // over a block a layer rests on
    bool mayLand(Level &level, const Vector3i &position) {
        const BlockState *state = level.peekBlockPtr(position.x, position.y, position.z);
        const BlockState *below = level.peekBlockPtr(position.x, position.y - 1, position.z);
        if (state == nullptr || below == nullptr)
            return false;

        const bool covers = BlockPrecipitation::isSnowloggable(*state)
                            && level.getBlockStateAtLayer(position.x, position.y, position.z, 1).mName == BlockNames::AIR;
        if (state->mName != BlockNames::AIR && !covers && !(isSnowLayer(*state) && !isFullLayer(*state)))
            return false;
        return SnowLayerBlock::canRestOn(*below);
    }

    // `layers` layers in the block, a plant the snow covers moved to the second layer
    bool setLayers(ServerNetworkHandler &owner, Level &level, const Vector3i &position, int layers,
                   const std::function<bool(const Vector3i &, BlockState &)> &allows) {
        const BlockState existing = level.getBlockState(position.x, position.y, position.z);
        BlockState snow = VanillaBlocks::SNOW_LAYER().toBlockState();
        snow.mStates.putInt(SNOW_LAYER_HEIGHT, layers - 1);
        if (!allows(position, snow))
            return false;

        FallingBlockSystem::setBlockState(owner, level, position, snow);
        if (BlockPrecipitation::isSnowloggable(existing)) {
            level.setBlockStateAtLayer(position.x, position.y, position.z, 1, existing);
            BlockActionHandler::broadcastBlockUpdate(owner, level, position, existing, 1);
        }
        return true;
    }
}

bool SnowLayerBlock::canRestOn(const BlockState &below) {
    if (isSnowLayer(below))
        return isFullLayer(below);

    BlockMaterialType material;
    if (!BlockMaterial::find(below, material))
        return hasSolidFace(below, PlacementOrientation::FACE_UP);
    if (material == BlockMaterialType::Leaves)
        return true;
    if (material == BlockMaterialType::Ice || material == BlockMaterialType::Barrier)
        return false;
    // fences, panes and bars keep the full block property, but the game refuses them by their own flags
    if (VanillaBlocks::getAs<FenceBlock>(below.mName) != nullptr
        || VanillaBlocks::getAs<ThinFenceBlock>(below.mName) != nullptr)
        return false;
    if (BlockMaterial::hasDefaultProperty(below))
        return true;
    if (VanillaBlocks::getAs<SlabBlock>(below.mName) != nullptr)
        return SlabBlock::isTopSlab(below);
    return VanillaBlocks::getAs<StairsBlock>(below.mName) != nullptr && below.mStates.getBool("upside_down_bit");
}

bool SnowLayerBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:snow_layer";
}

bool SnowLayerBlock::canBeReplaced(const BlockState &state) const {
    return state.mStates.getInt(SNOW_LAYER_HEIGHT, 0) < SNOW_LAYER_MAX_HEIGHT;
}

// one layer below its look, a single layer is walked through
bool SnowLayerBlock::getCollisionShape(const BlockState &state, const Actor *actor, AxisAlignedBB &shape) const {
    int eighths = std::min(SNOW_LAYER_MAX_HEIGHT, std::max(0, state.mStates.getInt(SNOW_LAYER_HEIGHT, 0)));
    if (actor != nullptr && actor->collidesAtSnowLayerLook())
        eighths++;

    shape = AxisAlignedBB(0.0f, 0.0f, 0.0f, 1.0f, (float) eighths / 8.0f, 1.0f);
    return true;
}

bool SnowLayerBlock::canPlaceAt(Level &level, const Vector3i &position, int blockFace) const {
    (void) blockFace;
    return canRestOn(belowOf(level, position));
}

bool SnowLayerBlock::watchesNeighbour(const Vector3i &position, const BlockState &state,
                                      const Vector3i *changed) const {
    (void) state;
    return changed != nullptr && changed->x == position.x && changed->z == position.z && changed->y < position.y;
}

void SnowLayerBlock::onNeighbourChanged(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                        const BlockState &state) const {
    (void) owner;
    (void) state;
    level.scheduleUpdate(position, 1);
}

// worlds from 1.21.10 on check a new layer 2 ticks after it is set
void SnowLayerBlock::onPlacedInLevel(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                     const BlockState &state) const {
    (void) owner;
    (void) state;
    level.scheduleUpdate(position, 2);
}

void SnowLayerBlock::onScheduledUpdate(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                       const BlockState &state) const {
    const Vector3i below(position.x, position.y - 1, position.z);
    const BlockState *support = level.peekBlockPtr(below.x, below.y, below.z);
    if (support == nullptr)
        return;

    // a layer that can neither rest nor fall there is removed, without drops
    if (!canFallOnto(level, below, *support) && !canRestOn(*support)) {
        BlockActionHandler::destroyBlock(owner, level, position, state, false, ItemStack::air());
        return;
    }
    fallIfUnsupported(owner, level, position, state, *support);
}

bool SnowLayerBlock::placeLanded(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                 const BlockState &state,
                                 const std::function<bool(const Vector3i &, BlockState &)> &allows,
                                 bool &placed) const {
    // a layer that isn't full and a plant stop a falling block above them; the game's falling layer lands inside
    Vector3i target = position;
    const BlockState *below = level.peekBlockPtr(position.x, position.y - 1, position.z);
    if (below != nullptr && ((isSnowLayer(*below) && !isFullLayer(*below)) || BlockPrecipitation::isSnowloggable(*below)))
        target.y -= 1;

    placed = mayLand(level, target);
    if (!placed)
        return true;

    const int layers = heightOf(state) + 1;
    const BlockState existing = level.getBlockState(target.x, target.y, target.z);
    if (!isSnowLayer(existing)) {
        setLayers(owner, level, target, layers, allows);
        return true;
    }

    const int room = SNOW_LAYER_MAX_HEIGHT - heightOf(existing);
    const int rest = layers - room;
    const Vector3i above(target.x, target.y + 1, target.z);
    if (setLayers(owner, level, target, heightOf(existing) + 1 + std::min(room, layers), allows) && rest >= 1
        && rest <= SNOW_LAYER_MAX_HEIGHT && mayLand(level, above))
        setLayers(owner, level, above, rest, allows);
    return true;
}

PlacementMergeResult SnowLayerBlock::mergePlacement(Level &level, const Vector3i &clickedPosition, int blockFace,
                                                    const Vector3f &clickPosition, Vector3i &position,
                                                    BlockState &state) const {
    (void) blockFace;
    (void) clickPosition;

    const Vector3i candidates[2] = {clickedPosition, position};
    for (const Vector3i &candidate: candidates) {
        const BlockState existing = stateAt(level, candidate);
        if (existing.mName != getIdentifier())
            continue;

        const int32_t height = existing.mStates.getInt(SNOW_LAYER_HEIGHT, 0);
        if (height >= SNOW_LAYER_MAX_HEIGHT)
            continue;

        Tag states = existing.mStates;
        states.putInt(SNOW_LAYER_HEIGHT, height + 1);
        position = candidate;
        state = BlockState(existing.mName, states);
        return PlacementMergeResult::Merged;
    }

    return PlacementMergeResult::None;
}

void SnowLayerBlock::onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                  const BlockState &state) const {
    // under more snow the layer neither melts nor falls
    const BlockState *above = level.peekBlockPtr(position.x, position.y + 1, position.z);
    if (above == nullptr || isSnowLayer(*above) || above->mName == BlockNames::SNOW)
        return;

    // block light melts a layer at 12 up to 4 at 15; below 12 only the weather melts, one layer
    const bool weatherMelts = meltsInWeather(level, position);
    const int light = RandomTickSystem::getBlockLight(level, position);
    const int layers = light >= SNOW_MELT_LIGHT_LEVEL ? light - (SNOW_MELT_LIGHT_LEVEL - 1) : weatherMelts ? 1 : 0;
    if (melt(owner, level, position, state, layers))
        return;

    // a layer that didn't melt away checks whether it must fall
    const BlockState *support = level.peekBlockPtr(position.x, position.y - 1, position.z);
    if (support != nullptr)
        fallIfUnsupported(owner, level, position, level.getBlockState(position.x, position.y, position.z), *support);
}
