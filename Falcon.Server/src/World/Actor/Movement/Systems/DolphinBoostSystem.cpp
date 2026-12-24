#include "World/Actor/Movement/Systems/DolphinBoostSystem.h"

#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/MovementEffectPacket.h"
#include "World/Actor/Component/ScanForDolphinTimerComponent.h"
#include "World/Actor/Mob/Neutral/DolphinActor.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "World/Actor/Movement/PlayerMovementContext.h"
#include "World/Actor/Player/ServerPlayer.h"

using namespace MovementPhysics;

namespace {
    // blocks around the player's box, on every side
    constexpr float SCAN_REACH = 5.0f;
    // the index is searched by position: room for half of both boxes
    constexpr float SCAN_MARGIN = 2.0f;
    constexpr int32_t BOOST_TICKS = 60;

    bool isDolphinNear(PlayerMovementContext &context) {
        const Vector3f &position = context.state.start;
        const AxisAlignedBB reach = boxAt(position, context.pose.mHeight, context.pose.mWidth)
                                            .expand(SCAN_REACH, SCAN_REACH, SCAN_REACH);
        bool nearby = false;
        context.owner.forEachActorNear(position, SCAN_REACH + SCAN_MARGIN, [&](ServerActor &actor) {
            nearby = nearby
                     || (dynamic_cast<DolphinActor *>(&actor) != nullptr && actor.sharesLevelWith(context.player)
                         && reach.intersectsWith(ActorPushSystem::boundingBoxOf(actor)));
        });
        return nearby;
    }
}

void DolphinBoostSystem::tick(PlayerMovementContext &context) {
    if (!context.abilities.swimming)
        return;

    // the client counts the same ticks and boosts itself: a search on another tick would pull it back
    ScanForDolphinTimerComponent &timer = context.player.getDolphinScan();
    if (--timer.mTicks > 0)
        return;

    timer.mTicks = ScanForDolphinTimerComponent::INTERVAL_TICKS;
    if (isDolphinNear(context))
        context.player.startMovementEffect(context.owner, MovementEffectType::DolphinBoost, BOOST_TICKS,
                                           context.input.getPacket().mTick - 1);
}
