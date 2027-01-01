#include "World/Level/Block/BlockSupport.h"

#include "World/Level/Block/Block.h"
#include "World/Level/Block/BlockData.h"
#include "World/Level/Block/BlockMaterial.h"
#include "World/Level/Block/BlockShape.h"
#include "World/Level/Block/FenceBlock.h"
#include "World/Level/Block/WallBlock.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Block/Systems/PistonSystem.h"
#include "World/Level/Block/Components/PlacementOrientation.h"
#include "World/Level/Level.h"
#include "World/Level/LevelGen/Overworld/Feature/Decoration/DecorationSupport.h"

namespace {
    const int FACE_OFFSETS[6][3] = {{0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}};
}

namespace BlockSupport {
    Vector3i supportOf(const Vector3i &position, int blockFace) {
        if (blockFace < 0 || blockFace > 5)
            return Vector3i(position.x, position.y - 1, position.z);

        return Vector3i(position.x - FACE_OFFSETS[blockFace][0], position.y - FACE_OFFSETS[blockFace][1],
                        position.z - FACE_OFFSETS[blockFace][2]);
    }

    bool isSolid(const BlockState &state) {
        const BlockData *data = BlockDataTable::find(state.mName.c_str());
        return data != nullptr && data->mSolid;
    }

    bool isReplaceable(const BlockState &state) {
        if (DecorationSupport::isAir(state))
            return true;

        const Block *block = VanillaBlocks::fromIdentifier(state.mName);
        return block != nullptr && block->canBeReplaced(state);
    }

    bool isReplaceableBy(const BlockState &state, const Block *placed) {
        return isReplaceable(state)
               && (placed == nullptr || placed->getIdentifier() != state.mName || placed->isReplacedByItsOwnKind());
    }

    bool isAttachable(const BlockState &support, int blockFace) {
        using PlacementOrientation::FACE_DOWN;
        using PlacementOrientation::FACE_UP;

        if (support.mName == "minecraft:farmland" || support.mName == "minecraft:grass_path")
            return blockFace == FACE_DOWN;

        // on every face, with its arm out too
        if (PistonSystem::isPiston(support.mName))
            return true;

        if (blockFace == FACE_DOWN)
            return isSolid(support) && !DecorationSupport::isTransparent(support);

        if (isSolid(support))
            return true;

        if (VanillaBlocks::getAs<WallBlock>(support.mName) != nullptr
            || VanillaBlocks::getAs<FenceBlock>(support.mName) != nullptr)
            return blockFace == FACE_UP;

        return false;
    }

    bool isSolidOrCauldron(const BlockState &support) {
        return isSolid(support) || support.mName == "minecraft:cauldron" || PistonSystem::isPiston(support.mName);
    }

    // the material flag signs, banners and cakes ask for; the shape speaks for the blocks of a pack
    bool canHold(const BlockState &support) {
        return (BlockMaterial::flagsOf(support) & BlockMaterial::FLAG_SUPPORTS_CAKE) != 0
               || !BlockShape::getRelativeShape(support).isEmpty();
    }

    bool isHeldFrom(Level &level, const Vector3i &position, int side) {
        const Vector3i at = PlacementOrientation::relativePosition(position, side);
        const BlockState *support = level.peekBlockPtr(at.x, at.y, at.z);
        return support == nullptr || canHold(*support);
    }
}
