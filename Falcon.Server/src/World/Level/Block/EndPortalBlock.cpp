#include "World/Level/Block/EndPortalBlock.h"

#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/BlockState.h"
#include "World/Level/Block/PortalHelpers.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/ItemStack.h"

#include <string>

FALCON_REGISTER_BLOCK(EndPortalBlock, 6);

using namespace PortalHelpers;

bool EndPortalBlock::matches(const std::string &identifier) {
    return identifier == END_PORTAL_IDENTIFIER;
}

bool EndPortalBlock::canSurvive(Level &level, const Vector3i &position, const BlockState &state) const {
    (void) state;

    const Vector3i sides[4] = {
            Vector3i(position.x - 1, position.y, position.z), Vector3i(position.x + 1, position.y, position.z),
            Vector3i(position.x, position.y, position.z - 1), Vector3i(position.x, position.y, position.z + 1)};

    const char *frame = level.getDimensionType() == DimensionType::TheEnd ? BlockNames::BEDROCK
                                                                       : END_PORTAL_FRAME_IDENTIFIER;
    for (const Vector3i &side: sides) {
        const std::string identifier = identifierAt(level, side.x, side.y, side.z);
        if (identifier != END_PORTAL_IDENTIFIER && identifier != frame)
            return false;
    }

    return true;
}

void EndPortalBlock::onNeighbourChanged(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                        const BlockState &state) const {
    if (canSurvive(level, position, state))
        return;

    BlockActionHandler::destroyBlock(owner, level, position, state, false, ItemStack::air());
}

void EndPortalBlock::onActorInside(ServerNetworkHandler &owner, Actor &actor, const Vector3i &position,
                                   const BlockState &state) const {
    (void) position;
    (void) state;

    if (actor.getPortalCooldown() > 0)
        return;

    // enable-end off: the portal stays, it just leads nowhere
    Level &from = owner.getLevelFor(actor);
    if (from.getDimensionType() != DimensionType::TheEnd && !owner.getWorldOf(from).hasLevel(DimensionType::TheEnd))
        return;

    actor.setLastPortalTick(owner.getCurrentTick());
    actor.setPortalTicks(0);

    Level &level = owner.getLevelFor(actor);
    const DimensionType current = level.getDimensionType();

    World &world = owner.getWorldOf(level);
    if (current != DimensionType::TheEnd) {
        Level &end = world.getLevel(DimensionType::TheEnd);
        if (!spawnObsidianPlatform(end, Vector3i(END_PLATFORM_X, END_PLATFORM_Y, END_PLATFORM_Z), &owner)) {
            actor.restartPortalCooldown();
            return;
        }

        actor.restartPortalCooldown();
        owner.changeActorLevel(
                actor, end,
                Vector3f((float) END_PLATFORM_X + 0.5f, (float) END_PLATFORM_Y + 1.0f, (float) END_PLATFORM_Z + 0.5f),
                DimensionChangeCause::Portal);
        return;
    }

    actor.restartPortalCooldown();
    if (ServerPlayer *player = dynamic_cast<ServerPlayer *>(&actor)) {
        owner.leaveTheEnd(*player);
        return;
    }

    Level &overworld = world.getOverworld();
    owner.changeActorLevel(actor, overworld, overworld.getSpawnPositionForPlayer(), DimensionChangeCause::Portal);
}

bool EndPortalBlock::spawnObsidianPlatform(Level &level, const Vector3i &position, ServerNetworkHandler *owner) {
    for (int dx = -2; dx <= 2; ++dx) {
        for (int dz = -2; dz <= 2; ++dz) {
            if (level.isSpawnProtected(Vector3i(position.x + dx, position.y, position.z + dz)))
                return false;
        }
    }

    const BlockState air((std::string(AIR_IDENTIFIER)));
    const BlockState obsidian((std::string(OBSIDIAN_IDENTIFIER)));

    for (int32_t blockX = position.x - 2; blockX <= position.x + 2; ++blockX) {
        for (int32_t blockZ = position.z - 2; blockZ <= position.z + 2; ++blockZ) {
            writeBlock(level, Vector3i(blockX, position.y - 1, blockZ), obsidian, owner);

            for (int32_t blockY = position.y; blockY <= position.y + 3; ++blockY) {
                writeBlock(level, Vector3i(blockX, blockY, blockZ), air, owner);
            }
        }
    }
    return true;
}
