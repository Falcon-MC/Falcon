#include "World/Level/Block/Block.h"

#include "World/Level/Block/Actor/BlockActor.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Components/BlockBehavior.h"
#include "World/Level/Block/Components/BlockBehaviorRegistry.h"
#include "World/Level/Block/Components/PlacementOrientation.h"
#include "World/Level/Block/BlockData.h"
#include "World/Level/Block/BlockSolidity.h"
#include "World/Inventory/Container.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Level/Level.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Protocol/Types/ItemStack.h"
#include "World/Level/Block/BlockNames.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace {
    const int32_t GRASS_SEED_CHANCE = 8;

    bool isSolidNeighbour(Level *level, const Vector3i &position) {
        if (level == nullptr)
            return false;

        const BlockState state = level->getBlockState(position.x, position.y, position.z);
        if (state.mName == BlockNames::AIR)
            return false;

        const BlockData *data = BlockDataTable::find(state.mName.c_str());
        return data != nullptr && data->mSolid;
    }
}

// fullness over 14, plus one once anything is in
int Block::containerSignal(Level &level, const Vector3i &position) {
    BlockActor *actor = level.getBlockActors().find(position);
    Container *container = actor == nullptr ? nullptr : actor->getContainer();
    return container == nullptr ? 0 : containerSignal(*container);
}

int Block::containerSignal(const Container &container) {
    if (container.getContainerSize() <= 0)
        return 0;

    float fullness = 0.0f;
    bool any = false;
    for (int slot = 0; slot < container.getContainerSize(); ++slot) {
        const ItemStack &item = container.getContainerItem(slot);
        if (item.isAir() || item.mCount <= 0)
            continue;

        fullness += (float) item.mCount / (float) std::max(1, PlayerInventory::getMaxStackSize(item));
        any = true;
    }

    fullness = fullness / (float) container.getContainerSize() * 14.0f;
    return (int) std::floor(fullness) + (any ? 1 : 0);
}

const BlockData *Block::getData() const {
    return BlockDataTable::find(mIdentifier.c_str());
}

BlockState Block::applyPlacementOrientation(const BlockState &state, const BlockPlacementContext &context) const {
    using namespace PlacementOrientation;

    Tag states = state.mStates;
    const int face = context.mFace;
    const int oppositeFacing = context.mOppositeFacing;
    const int ordinal = context.mOrdinal;

    if (states.contains("minecraft:cardinal_direction"))
        states.putString("minecraft:cardinal_direction", cardinalName(oppositeFacing));

    if (states.contains("minecraft:block_face"))
        states.putString("minecraft:block_face", faceName(face));

    if (states.contains("facing_direction"))
        states.putInt("facing_direction", oppositeFacing);

    if (states.contains("minecraft:facing_direction"))
        states.putString("minecraft:facing_direction", faceName(oppositeFacing));

    if (states.contains("lever_direction"))
        states.putString("lever_direction", leverDirection(face, context.mPlayerFacing));

    if (states.contains("torch_facing_direction"))
        states.putString("torch_facing_direction", torchFacingDirection(face));

    if (states.contains("direction")) {
        int direction = ordinal;
        if (states.contains("attachment"))
            direction = face >= FACE_NORTH ? horizontalOrdinal(face) : horizontalOrdinal(oppositeFacing);
        states.putInt("direction", direction);
    }

    if (states.contains("attachment")) {
        const char *attachment = face == FACE_UP ? "standing" : (face == FACE_DOWN ? "hanging" : "side");
        states.putString("attachment", attachment);
    }

    if (states.contains("weirdo_direction"))
        states.putInt("weirdo_direction", weirdoDirection(context.mPlayerFacing));

    if (states.contains("ground_sign_direction"))
        states.putInt("ground_sign_direction", signRotation(context.mYaw));

    if (states.contains("coral_fan_direction"))
        states.putInt("coral_fan_direction", face >= FACE_NORTH ? face - FACE_NORTH : 0);

    // clings to the block that was clicked: the side opposite the clicked face, added to the sides already there
    if (states.contains("multi_face_direction_bits")) {
        int bits = multiFaceBit(face ^ 1);
        if (context.mLevel != nullptr) {
            const BlockState existing = context.mLevel->getBlockState(context.mBlockPosition.x, context.mBlockPosition.y,
                                                                     context.mBlockPosition.z);
            if (existing.mName == state.mName)
                bits |= existing.mStates.getInt("multi_face_direction_bits", 0);
        }
        states.putInt("multi_face_direction_bits", bits);
    }

    if (states.contains("pillar_axis"))
        states.putString("pillar_axis", pillarAxis(face));

    if (states.contains("upside_down_bit")) {
        const bool upsideDown = face == FACE_DOWN || (face != FACE_UP && context.mClickPosition.y > 0.5f);
        states.putByte("upside_down_bit", upsideDown ? 1 : 0);
    }

    if (states.contains("minecraft:vertical_half")) {
        const bool top = face == FACE_DOWN || (face != FACE_UP && context.mClickPosition.y > 0.5f);
        states.putString("minecraft:vertical_half", top ? "top" : "bottom");
    }

    if (states.contains("hanging")) {
        const bool hanging = face == FACE_DOWN
                             || (face != FACE_UP
                                 && !isSolidNeighbour(context.mLevel,
                                                      relativePosition(context.mBlockPosition, FACE_DOWN)));
        states.putByte("hanging", hanging ? 1 : 0);
    }

    if (states.contains("upper_block_bit"))
        states.putByte("upper_block_bit", 0);

    if (states.contains("open_bit"))
        states.putByte("open_bit", 0);

    if (states.contains("head_piece_bit"))
        states.putByte("head_piece_bit", 0);

    if (states.contains("door_hinge_bit"))
        states.putByte("door_hinge_bit", 0);

    if (states.contains("orientation"))
        states.putString("orientation", crafterOrientation(context.mPitch, oppositeFacing));

    return BlockState(state.mName, states);
}

std::vector<BlockPlacementEntry> Block::getPlacementBlocks(Level &level, const Vector3i &position,
                                                           const BlockState &state, int playerFacing) const {
    (void) level;
    (void) position;
    (void) state;
    (void) playerFacing;
    return {};
}

std::vector<Vector3i> Block::getAffectedBlocks(Level &level, const Vector3i &position, const BlockState &state) const {
    (void) level;
    (void) position;
    (void) state;
    return {};
}

bool Block::isShears(const ItemStack &tool) {
    return tool.mDefinition != nullptr && tool.mDefinition->getIdentifier() == "minecraft:shears";
}

bool Block::hasSilkTouch(const ItemStack &tool) {
    return ItemEnchantments::getLevel(tool, EnchantmentIds::SILK_TOUCH) > 0;
}

int32_t Block::multifaceCount(const BlockState &state) {
    int32_t bits = state.mStates.getInt("multi_face_direction_bits", 0);
    int32_t count = 0;
    for (; bits > 0; bits >>= 1)
        count += bits & 1;
    return count;
}

std::vector<BlockDrop> Block::grassDrops(const std::string &shearedItem, int32_t shearedCount, const ItemStack &tool) {
    std::vector<BlockDrop> drops;
    if (isShears(tool)) {
        drops.push_back({shearedItem, shearedCount});
        return drops;
    }

    if (rand() % GRASS_SEED_CHANCE == 0)
        drops.push_back({"minecraft:wheat_seeds", 1});
    return drops;
}

bool Block::pushesItemsOut(const BlockState &state) const {
    return BlockSolidity::isSolid(state.mName);
}

bool Block::canSurvive(Level &level, const Vector3i &position, const BlockState &state) const {
    (void) level;
    (void) position;
    (void) state;
    return true;
}

void Block::onNeighbourChanged(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                               const BlockState &state) const {
    if (canSurvive(level, position, state))
        return;

    BlockActionHandler::destroyBlock(owner, level, position, state, true, ItemStack::air());
}

const BlockBehavior &Block::getBehavior() const {
    const BlockData *data = getData();
    if (data != nullptr && data->mBehaviorIdentifier != nullptr)
        return BlockBehaviorRegistry::get(data->mBehaviorIdentifier);
    return BlockBehaviorRegistry::get(mIdentifier);
}

float Block::getFrictionFactor() const {
    return getBehavior().getFrictionFactor();
}

bool Block::onEntityLand(Actor &actor, float downwardVelocity) const {
    return getBehavior().onEntityLand(actor, downwardVelocity);
}

std::optional<float> Block::getFallDamage(const Actor &actor, float vanillaFallDamage) const {
    return getBehavior().getFallDamage(actor, vanillaFallDamage);
}

float Block::getFallDistanceMultiplier() const {
    return getBehavior().getFallDistanceMultiplier();
}
