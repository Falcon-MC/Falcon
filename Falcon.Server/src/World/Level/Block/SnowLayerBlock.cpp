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
#include "World/Level/Block/Systems/RandomTickSystem.h"
#include "World/Level/Block/ThinFenceBlock.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Level.h"
#include "World/Level/Block/BlockNames.h"

#include <algorithm>

FALCON_REGISTER_BLOCK(SnowLayerBlock, 340);

using namespace PlacementHelpers;

namespace {
    const int SNOW_LAYER_MAX_HEIGHT = 7;
    const int SNOW_MELT_LIGHT_LEVEL = 12;
    const char *SNOW_LAYER_HEIGHT = "height";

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

    void fallIfUnsupported(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                           const BlockState &state, const BlockState &support) {
        if (!isLostSupport(support))
            return;
        // a layer holding a plant in its space stays
        if (level.getBlockStateAtLayer(position.x, position.y, position.z, 1).mName != BlockNames::AIR)
            return;
        FallingBlockSystem::spawnFallingBlock(owner, level, position, state);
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
    if (RandomTickSystem::getBlockLight(level, position) >= SNOW_MELT_LIGHT_LEVEL) {
        BlockChangeSystem::change(level, position, BlockState(BlockNames::AIR), BlockChangeCause::Fade, true);
        return;
    }

    // a layer that didn't melt checks whether it must fall
    const BlockState *support = level.peekBlockPtr(position.x, position.y - 1, position.z);
    if (support != nullptr)
        fallIfUnsupported(owner, level, position, state, *support);
}
