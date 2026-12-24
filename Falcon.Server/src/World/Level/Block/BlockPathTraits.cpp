#include "World/Level/Block/BlockPathTraits.h"

#include "World/Level/Block/BannerBlock.h"
#include "World/Level/Block/BlockMaterial.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/BlockShape.h"
#include "World/Level/Block/CactusBlock.h"
#include "World/Level/Block/CarpetBlock.h"
#include "World/Level/Block/ChestBlock.h"
#include "World/Level/Block/ContainerBlock.h"
#include "World/Level/Block/DoorOrientationBlock.h"
#include "World/Level/Block/FenceBlock.h"
#include "World/Level/Block/FenceGateBlock.h"
#include "World/Level/Block/FireBlock.h"
#include "World/Level/Block/HoneyBlock.h"
#include "World/Level/Block/MagmaBlock.h"
#include "World/Level/Block/OpenableBlock.h"
#include "World/Level/Block/PowderSnowBlock.h"
#include "World/Level/Block/PressurePlateBlock.h"
#include "World/Level/Block/ScaffoldingBlock.h"
#include "World/Level/Block/SignBlock.h"
#include "World/Level/Block/SnowLayerBlock.h"
#include "World/Level/Block/StairsBlock.h"
#include "World/Level/Block/TrapDoorBlock.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Block/WallBannerBlock.h"
#include "World/Level/Block/WallBlock.h"
#include "World/Level/Block/WallSignBlock.h"

#include <string>
#include <unordered_map>

using namespace BlockPathTraits;

namespace {
    // their traits change with their states
    const uint32_t CAMPFIRE = 1u << 25;
    const uint32_t SNOW_LAYER = 1u << 26;
    const uint32_t SIGN = 1u << 27;
    const uint32_t PITCHER_CROP = 1u << 28;
    const uint32_t STATEFUL = DOOR | TRAPDOOR | FENCE_GATE | CAMPFIRE | SNOW_LAYER | SIGN | PITCHER_CROP;

    // eight layers fill the block
    const int32_t FULL_SNOW_HEIGHT = 7;

    template <typename Type>
    bool isA(const Block &block) {
        return dynamic_cast<const Type *>(&block) != nullptr;
    }

    uint32_t materialTraits(BlockMaterialType material) {
        const uint8_t flags = BlockMaterial::flagsOf(material);
        uint32_t traits = 0;
        // lava is no solid either, yet the game's liquids turn the search away from it
        if ((flags & BlockMaterial::FLAG_SOLID) == 0 && material != BlockMaterialType::Lava)
            traits |= PATHABLE;
        // the bit that keeps a cake up is the material's blocks motion
        if ((flags & BlockMaterial::FLAG_SUPPORTS_CAKE) != 0)
            traits |= BLOCKS_MOTION;
        if ((flags & (BlockMaterial::FLAG_SOLID | BlockMaterial::FLAG_BIT0)) == BlockMaterial::FLAG_SOLID)
            traits |= BED;

        switch (material) {
            case BlockMaterialType::Water:
                return traits | WATER;
            case BlockMaterialType::Lava:
                return traits | LAVA;
            case BlockMaterialType::Fire:
                return traits | FIRE;
            case BlockMaterialType::Portal:
                return traits | PORTAL;
            default:
                return traits;
        }
    }

    uint32_t containerTraits(const Block &block) {
        const ContainerBlockDefinition *definition = ContainerBlock::findDefinition(block.getIdentifier());
        if (definition == nullptr)
            return 0;
        if (definition->mKind == ContainerBlockKind::Campfire)
            return CAMPFIRE | HOT | HARMFUL;
        return definition->mKind == ContainerBlockKind::Shelf ? SHELF : 0;
    }

    uint32_t classTraits(const Block &block) {
        if (isA<DoorOrientationBlock>(block))
            return block.getIdentifier() == BlockNames::IRON_DOOR ? DOOR | IRON_DOOR : DOOR;
        if (isA<TrapDoorBlock>(block))
            return TRAPDOOR;
        if (isA<FenceGateBlock>(block))
            return FENCE_GATE;
        if (isA<FenceBlock>(block) || isA<WallBlock>(block))
            return FENCE;
        if (isA<StairsBlock>(block))
            return STAIRS;
        if (isA<CarpetBlock>(block))
            return CARPET | COVERING;
        if (isA<ChestBlock>(block))
            return COVERING;
        if (isA<CactusBlock>(block))
            return CACTUS | HARMFUL;
        if (isA<FireBlock>(block))
            return HARMFUL;
        if (isA<MagmaBlock>(block))
            return MAGMA | HOT | HARMFUL;
        if (isA<HoneyBlock>(block))
            return HONEY;
        if (isA<PowderSnowBlock>(block))
            return POWDER_SNOW;
        if (isA<ScaffoldingBlock>(block))
            return SCAFFOLDING;
        if (isA<SnowLayerBlock>(block))
            return SNOW_LAYER;
        if (isA<SignBlock>(block))
            return SIGN;
        if (isA<WallSignBlock>(block) || isA<BannerBlock>(block) || isA<WallBannerBlock>(block)
            || isA<PressurePlateBlock>(block))
            return PATHABLE;
        if (isA<ContainerBlock>(block))
            return containerTraits(block);
        if (block.getIdentifier() == BlockNames::DRIED_KELP_BLOCK)
            return COVERING;
        return block.getIdentifier() == BlockNames::PITCHER_CROP ? PITCHER_CROP : 0;
    }

    uint32_t typeTraits(const Block &block, const BlockState &state) {
        static std::unordered_map<int32_t, uint32_t> kept;
        const auto found = kept.find(block.getTypeId());
        if (found != kept.end())
            return found->second;

        BlockMaterialType material;
        // a block of a pack is solid unless its collision is off; not kept: a reload can change it
        if (!BlockMaterial::find(state, material))
            return classTraits(block)
                   | (BlockShape::getRelativeShape(state).isEmpty() ? PATHABLE : BLOCKS_MOTION | BED);

        uint32_t traits = materialTraits(material) | classTraits(block);
        if (state.mName == BlockNames::AIR)
            traits |= AIR;
        // no solid either, and still in the way
        if (state.mName == BlockNames::END_ROD)
            traits &= ~PATHABLE;
        kept.emplace(block.getTypeId(), traits);
        return traits;
    }
}

uint32_t BlockPathTraits::of(const BlockState &state) {
    const Block *block = VanillaBlocks::fromState(state);
    if (block == nullptr)
        return BlockShape::getRelativeShape(state).isEmpty() ? PATHABLE : BLOCKS_MOTION | BED;

    uint32_t traits = typeTraits(*block, state);
    if ((traits & STATEFUL) == 0)
        return traits;

    if ((traits & (DOOR | TRAPDOOR | FENCE_GATE)) != 0)
        return OpenableBlock::isOpen(state) ? traits | OPEN : traits;
    if ((traits & CAMPFIRE) != 0)
        return state.mStates.getBool("extinguished") ? traits & ~(HOT | HARMFUL) : traits;
    if ((traits & SNOW_LAYER) != 0)
        return state.mStates.getInt("height") == FULL_SNOW_HEIGHT ? traits & ~PATHABLE : traits;
    if ((traits & PITCHER_CROP) != 0)
        return state.mStates.getBool("upper_block_bit") ? traits : traits & ~PATHABLE;
    // a hanging sign under a chain; the one on a wall is in the way
    return state.mStates.getBool("hanging", true) ? traits | PATHABLE : traits;
}
