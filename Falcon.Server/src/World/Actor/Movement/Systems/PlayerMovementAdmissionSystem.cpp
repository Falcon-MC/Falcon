#include "World/Actor/Movement/Systems/PlayerMovementAdmissionSystem.h"

#include <cmath>
#include "World/Actor/Movement/PlayerMovementContext.h"
#include "World/Actor/Movement/PlayerMovementValidator.h"
#include "World/Actor/Movement/Systems/PlayerPredictionSystem.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Level/Block/Block.h"
#include "World/Level/Block/BlockTypeIds.h"
#include "Network/ServerNetworkHandler.h"
#include "Server/PropertiesSettings.h"

using namespace MovementPhysics;

namespace {
    // not replayed is not unchecked: an input claiming a place too far to reach in one step, a column the
    // server never loaded included, is put back; a seat moves its rider itself
    void putBackBeyondStep(PlayerMovementContext &context, const Vector3f &start) {
        if (context.player.isRiding() || PlayerMovementValidator::isWithinStep(start, *context.prediction.feetPosition))
            return;
        *context.prediction.feetPosition = start;
        PlayerPredictionSystem::correct(context, start, Vector3f(0.0f, 0.0f, 0.0f), context.player.isOnGround());
    }
}

bool PlayerMovementAdmissionSystem::prepare(PlayerMovementContext &context) {
    auto &state = context.state;
    const auto &input = context.input;

    const ItemStack &boots = context.player.getInventory().getArmor(PlayerInventory::ARMOR_FEET);
    state.start = context.player.hasSimulatedPosition() ? context.player.getSimulatedPosition()
                                                        : context.player.getPosition();
    const Block *soulSupport = blockAt(context.blocks, state.start.x, state.start.y - SUPPORT_PROBE_DEPTH,
                                       state.start.z);
    // the modifier stays over air while jumping, refreshed on the next non-air block
    if (soulSupport != nullptr && soulSupport->getTypeId() != BlockTypeIds::AIR) {
        context.player.getEffects().setMovementSpeedBonus(soulSpeedBonus(boots, *soulSupport));
    }
    // a simulated player has no client position to fall back on: the server always simulates it
    if (!context.player.isSimulated() && !context.owner.getProperties().getMovementSimulation()) {
        putBackBeyondStep(context, context.player.getPosition());
        context.player.clearMovementSimulation();
        return false;
    }

    // only server state decides to skip: a server teleport keeps a movement change pending until acked, riding is
    // server state; the client's HandleTeleport and vehicle flags aren't trusted: one bit would let it go anywhere
    const bool skip = context.player.isRiding() || context.player.isSleeping()
                      || context.player.skipsForPendingMovementChange();
    if (skip || !chunkLoaded(context.level, state.start)
        || !chunkLoaded(context.level, *context.prediction.feetPosition)) {
        putBackBeyondStep(context, state.start);
        context.player.clearMovementSimulation();
        return false;
    }
    // still where the teleport put it: the client may be waiting for the chunk and doesn't fall meanwhile
    if (context.player.isSettlingAfterTeleport()) {
        const Vector3f &reported = *context.prediction.feetPosition;
        if (std::fabs(reported.x - state.start.x) < 0.0001f && std::fabs(reported.y - state.start.y) < 0.0001f
            && std::fabs(reported.z - state.start.z) < 0.0001f) {
            context.player.clearMovementSimulation();
            return false;
        }
        context.player.finishTeleportSettle();
    }

    return true;
}
