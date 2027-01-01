#include "World/Level/Block/FarmlandBlock.h"

#include "Scripting/Content/CustomContentRegistry.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockData.h"
#include "World/Level/Block/BlockIdentifier.h"
#include "World/Level/Block/BlockMaterial.h"
#include "World/Level/Block/BlockShape.h"
#include "World/Level/Block/CropBlock.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/LevelGen/Overworld/Feature/Decoration/DecorationSupport.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Level/Block/BlockNames.h"
#include "Core/Event/EventBus.h"

#include <random>

FALCON_REGISTER_BLOCK(FarmlandBlock, 245);

// 15/16 high, like a dirt path
bool FarmlandBlock::getCollisionShape(const BlockState &state, const Actor *actor, AxisAlignedBB &shape) const {
    (void) state;
    (void) actor;
    shape = AxisAlignedBB(0.0f, 0.0f, 0.0f, 1.0f, 0.9375f, 1.0f);
    return true;
}

namespace {
    const char *MOISTURE_STATE = "moisturized_amount";
    const int32_t MAX_MOISTURE = 7;
    const int32_t WATER_SEARCH_RADIUS = 4;
    const float TRAMPLE_FALL_OFFSET = 0.5f;
    const float TRAMPLE_MIN_VOLUME = 0.512f;

    void changeMoisture(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const BlockState &state,
                        int oldMoisture, int moisture) {
        EventSignal<FarmlandHydrationChangeBeforeEvent> &hydration =
                owner.getEventBus().before().mFarmlandHydrationChange;
        if (hydration.hasSubscribers()) {
            FarmlandHydrationChangeBeforeEvent event(level, position, oldMoisture, moisture);
            hydration.emit(event);
            if (event.isCancelled())
                return;
            moisture = event.mMoisture;
        }
        level.setBlock(position, DecorationSupport::withState(state, MOISTURE_STATE, moisture), false);
    }

    bool isWater(const BlockState &state) {
        return state.mName == BlockNames::WATER || state.mName == "minecraft:flowing_water";
    }

    float nextFloat() {
        static std::mt19937 generator{std::random_device{}()};
        std::uniform_real_distribution<float> distribution(0.0f, 1.0f);
        return distribution(generator);
    }

    bool canTrample(Level &level, Actor &actor) {
        if (dynamic_cast<ServerPlayer *>(&actor) != nullptr)
            return true;

        const MobActor *mob = dynamic_cast<MobActor *>(&actor);
        if (mob == nullptr || !level.getGameRules().getBool("mobgriefing"))
            return false;

        const ActorSize size = mob->getSize();
        return size.mWidth * size.mWidth * size.mHeight > TRAMPLE_MIN_VOLUME;
    }
}

bool FarmlandBlock::matches(const std::string &identifier) {
    return identifier == IDENTIFIER;
}

bool FarmlandBlock::isMoist(const BlockState &state) {
    return state.mStates.getInt(MOISTURE_STATE) > 0;
}

void FarmlandBlock::onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                 const BlockState &state) const {
    const int32_t moisture = state.mStates.getInt(MOISTURE_STATE, 0);

    if (isHydrated(level, position)) {
        if (moisture < MAX_MOISTURE)
            changeMoisture(owner, level, position, state, moisture, MAX_MOISTURE);
        return;
    }

    if (moisture > 0) {
        changeMoisture(owner, level, position, state, moisture, moisture - 1);
        return;
    }

    if (!maintainsFarmland(level, position))
        BlockChangeSystem::change(level, position, BlockState(BlockNames::DIRT), BlockChangeCause::Fade, true);
}

void FarmlandBlock::onNeighbourChanged(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                       const BlockState &state) const {
    (void) owner;
    (void) state;

    if (isCoveredBy(level.getBlockState(position.x, position.y + 1, position.z)))
        turnToDirt(level, position);
}

// measured on BDS 1.26.70 with every block: slabs, stairs, fences, glass, leaves, ice and chests let it live
bool FarmlandBlock::isCoveredBy(const BlockState &above) {
    // the newest of these have no data of their own here yet
    if (BlockIdentifier::startsWith(above.mName, "minecraft:")
        && (BlockIdentifier::endsWithAny(above.mName, {"_stairs", "_wall"})
            || (BlockIdentifier::endsWith(above.mName, "_slab")
                && !BlockIdentifier::endsWith(above.mName, "_double_slab")
                && above.mName.find("double_cut_copper_slab") == std::string::npos)))
        return false;
    if (BlockDataTable::find(above.mName.c_str()) == nullptr)
        return Level::isSolid(above);
    if (BlockIdentifier::equalsAny(above.mName, {"minecraft:beacon", "minecraft:camera", "minecraft:chemical_heat",
                                                 "minecraft:glowstone", "minecraft:honey_block", "minecraft:jigsaw",
                                                 "minecraft:mud", "minecraft:sea_lantern", "minecraft:soul_sand",
                                                 "minecraft:structure_block", "minecraft:underwater_tnt"}))
        return true;
    if (BlockIdentifier::equalsAny(above.mName, {"minecraft:chorus_flower", "minecraft:compound_creator",
                                                 "minecraft:element_constructor",
                                                 "minecraft:invisible_bedrock", "minecraft:lab_table",
                                                 "minecraft:mangrove_roots", "minecraft:material_reducer",
                                                 "minecraft:piston", "minecraft:sticky_piston"}))
        return false;
    BlockMaterialType material;
    if (BlockMaterial::find(above, material)) {
        if (material == BlockMaterialType::Glass || material == BlockMaterialType::Ice
            || material == BlockMaterialType::Leaves || material == BlockMaterialType::Grate
            || material == BlockMaterialType::Cactus)
            return false;
        if ((BlockMaterial::flagsOf(material) & BlockMaterial::FLAG_SOLID) == 0
            || !BlockMaterial::hasDefaultProperty(above))
            return false;
    }
    return BlockShape::isFullCube(above);
}

void FarmlandBlock::onFallOn(ServerNetworkHandler &owner, Actor &actor, const Vector3i &position,
                             const BlockState &state, float fallDistance) const {
    (void) state;

    Level &level = owner.getLevelFor(actor);
    if (level.isSpawnProtected(position) || nextFloat() >= fallDistance - TRAMPLE_FALL_OFFSET
        || !canTrample(level, actor))
        return;

    EventSignal<FarmlandTrampleBeforeEvent> &trample = owner.getEventBus().before().mFarmlandTrample;
    if (trample.hasSubscribers()) {
        FarmlandTrampleBeforeEvent event(level, actor, position);
        trample.emit(event);
        if (event.isCancelled())
            return;
    }
    turnToDirt(level, position);
}

bool FarmlandBlock::isHydrated(Level &level, const Vector3i &position) {
    return isNearWater(level, position) || isRainingAbove(level, position);
}

bool FarmlandBlock::isNearWater(Level &level, const Vector3i &position) {
    for (int32_t y = position.y; y <= position.y + 1; ++y) {
        for (int32_t x = position.x - WATER_SEARCH_RADIUS; x <= position.x + WATER_SEARCH_RADIUS; ++x) {
            for (int32_t z = position.z - WATER_SEARCH_RADIUS; z <= position.z + WATER_SEARCH_RADIUS; ++z) {
                const BlockState *base = level.peekBlockPtr(x, y, z);
                const BlockState *liquid = level.peekBlockPtr(x, y, z, 1);
                if ((base != nullptr && isWater(*base)) || (liquid != nullptr && isWater(*liquid)))
                    return true;
            }
        }
    }

    return false;
}

bool FarmlandBlock::isRainingAbove(Level &level, const Vector3i &position) {
    if (!level.hasSkyLight() || !level.isRaining() || !level.canRainAt(position.x, position.z))
        return false;

    return level.getHeightAt(position.x, position.z) <= position.y + 1;
}

bool FarmlandBlock::maintainsFarmland(Level &level, const Vector3i &position) {
    const BlockState above = level.getBlockState(position.x, position.y + 1, position.z);
    if (VanillaBlocks::getAs<CropBlock>(above.mName) != nullptr)
        return true;
    // the crop of a pack
    return CustomContentRegistry::getInstance().findBlock(above.mName) != nullptr && !Level::isSolid(above);
}

void FarmlandBlock::turnToDirt(Level &level, const Vector3i &position) {
    level.setBlock(position, BlockState(BlockNames::DIRT), true);
}
