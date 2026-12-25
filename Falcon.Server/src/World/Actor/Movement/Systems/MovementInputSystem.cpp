#include "World/Actor/Movement/Systems/MovementInputSystem.h"
#include "World/Actor/Movement/PlayerMovementContext.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Item/EnchantmentData.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Level/Level.h"

#include <algorithm>
#include <cmath>

using namespace MovementPhysics;

void MovementInputSystem::tick(PlayerMovementContext &context) {
    auto &input = context.input;
    auto &abilities = context.abilities;
    auto &travel = context.travel;

    input.pressingSneak = input.getPacket().hasInputFlag((int32_t) PlayerAuthInputData::Sneaking);

    // the client keeps sprinting only while moving forward: forward > 0, length >= 1/sqrt(2), sideways <= 1/sqrt(2),
    // else it stops on its own; omnisprint is simulated as walking
    const float moveForward = input.getPacket().mMotionY;
    const float moveSideways = input.getPacket().mMotionX;
    const float moveLength = std::sqrt(moveForward * moveForward + moveSideways * moveSideways);
    if (moveForward <= 0.0f || moveLength < SPRINT_INPUT_AXIS || std::fabs(moveSideways) > SPRINT_INPUT_AXIS)
        abilities.sprinting = false;

    // the client already scales its move vector by the item-use slowdown (0.35 squared eating or drawing a bow):
    // don't apply it twice
    float maxImpulse = 1.0f;
    SneakingComponent &sneaking = context.player.getSneakSpeed();
    if (!abilities.flying && !abilities.swimming && (context.pose.mSneaking || context.pose.mCrawling))
        maxImpulse *= sneaking.mInputMultiplier;
    // for the next input, from the flags the last one left: the client's order
    const ActorFlags &flags = context.player.getFlags();
    int32_t swiftSneak = 0;
    if (flags.get(ActorFlag::Sneaking) || flags.get(ActorFlag::Crawling))
        swiftSneak = ItemEnchantments::getLevel(context.player.getInventory().getArmor(PlayerInventory::ARMOR_LEGS),
                                                EnchantmentIds::SWIFT_SNEAK);
    sneaking.mInputMultiplier = std::min(SNEAK_INPUT + SWIFT_SNEAK_PER_LEVEL * (float) swiftSneak, 1.0f);
    // the wire move vector is already pose-scaled (sneaking sends 0.3): the pose only bounds it, scaling again
    // would slow a sneaking player to 0.09
    const float sideways = std::clamp(input.getPacket().mMotionX, -maxImpulse, maxImpulse);
    const float forward = std::clamp(input.getPacket().mMotionY, -maxImpulse, maxImpulse);
    // the game normalizes the 2D input before damping
    const float length = std::sqrt(sideways * sideways + forward * forward);
    const float scale = IMPULSE_SCALE / std::max(1.0f, length);
    input.sideways = sideways * scale;
    input.forward = forward * scale;
    // movement (2) or lateral movement (4) locked: a client that walks anyway is corrected back
    if (context.player.isInputLocked(2) || context.player.isInputLocked(4)) {
        input.sideways = 0.0f;
        input.forward = 0.0f;
    }
    // one way alone: forward (9), backward (10), left (11), right (12)
    if (context.player.isInputLocked(9))
        input.forward = std::min(input.forward, 0.0f);
    if (context.player.isInputLocked(10))
        input.forward = std::max(input.forward, 0.0f);
    if (context.player.isInputLocked(11))
        input.sideways = std::min(input.sideways, 0.0f);
    if (context.player.isInputLocked(12))
        input.sideways = std::max(input.sideways, 0.0f);
}
