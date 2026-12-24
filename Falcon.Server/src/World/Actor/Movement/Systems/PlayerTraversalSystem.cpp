#include "World/Actor/Movement/Systems/PlayerTraversalSystem.h"
#include "World/Actor/Movement/PlayerMovementContext.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/Block.h"
#include "World/Level/Level.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "World/Inventory/PlayerInventory.h"

#include <algorithm>
#include <cmath>

using namespace MovementPhysics;

void PlayerTraversalSystem::tick(PlayerMovementContext &context) {
    auto &state = context.state;
    auto &input = context.input;
    auto &abilities = context.abilities;
    auto &contact = context.contact;
    auto &travel = context.travel;

    const ItemStack &boots = context.player.getInventory().getArmor(PlayerInventory::ARMOR_FEET);
    const Block *inside = blockAt(context.blocks, state.start.x, state.start.y, state.start.z);
    BlockTraversal traversal = inside == nullptr ? BlockTraversal::None : inside->getTraversal();
    if (traversal == BlockTraversal::None && context.player.hasSupportingBlock()) {
        const Vector3i &support = context.player.getSupportingBlock();
        const Block *supporting = blockAt(context.blocks, (float) support.x, (float) support.y, (float) support.z);
        if (supporting != nullptr && supporting->getTraversal() == BlockTraversal::Scaffolding)
            traversal = BlockTraversal::Scaffolding;
    }
    context.autoClimb.scaffoldDescend = false;
    if (abilities.flying || abilities.gliding || context.waterTravel.active || context.liquidTravel.lava)
        traversal = BlockTraversal::None;
    if (traversal == BlockTraversal::Scaffolding) {
        if (input.pressingSneak) {
            state.velocity.y = -TRAVERSAL_SPEED;
            context.autoClimb.scaffoldDescend = true;
        } else if (input.jumpHeld) {
            state.velocity.y = TRAVERSAL_SPEED;
        }
    } else if (traversal == BlockTraversal::PowderSnow) {
        if (input.pressingSneak)
            state.velocity.y = -TRAVERSAL_SPEED;
        else if (input.jumpHeld && !boots.isAir() && boots.mDefinition->getIdentifier() == LEATHER_BOOTS)
            state.velocity.y = POWDER_SNOW_ASCEND_SPEED;
    }

    // a pack block's minecraft:climbable sets climbing and holding still while sneaking apart
    bool climbs = inside != nullptr && inside->isClimbable();
    bool holds = climbs;
    const BlockState *insideState =
            context.blocks.peekBlockPtr((int32_t) std::floor(state.start.x), (int32_t) std::floor(state.start.y),
                                       (int32_t) std::floor(state.start.z));
    if (const CustomBlockDefinition *custom =
                insideState == nullptr ? nullptr : CustomContentRegistry::getInstance().findBlock(insideState->mName)) {
        climbs = custom->mCanClimb;
        holds = custom->mCanHoldPositionWhileSneaking;
    }
    if (!abilities.flying && !abilities.gliding && (climbs || holds) && traversal == BlockTraversal::None) {
        if (climbs) {
            state.velocity.y = std::max(state.velocity.y, -CLIMB_SPEED);
            if (input.jumpHeld)
                state.velocity.y = CLIMB_SPEED;
        }
        if (holds && context.pose.mSneaking && state.velocity.y < 0.0f)
            state.velocity.y = 0.0f;
    }
}
