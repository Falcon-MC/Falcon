#include "World/Level/Block/Systems/BlockContactSystem.h"

#include "Scripting/Content/CustomContentRegistry.h"
#include "Scripting/ScriptEngine.h"
#include "World/Actor/Movement/MovementConstants.h"
#include "World/Actor/ServerActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Level.h"
#include "World/Level/Vibration/GameEvent.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Level/Block/BlockNames.h"

#include <cmath>

using MovementPhysics::BLOCK_CONTACT_TRIM;

namespace {
    const float STEP_PROBE_DEPTH = 0.01f;

    const Block *blockBelow(Level &level, const Vector3f &position, Vector3i &below, const BlockState *&state) {
        below = Vector3i((int32_t) std::floor(position.x), (int32_t) std::floor(position.y - STEP_PROBE_DEPTH),
                         (int32_t) std::floor(position.z));
        if (!level.isChunkResident(below.x >> 4, below.z >> 4))
            return nullptr;

        state = level.peekBlockPtr(below.x, below.y, below.z);
        return state == nullptr ? nullptr : VanillaBlocks::fromIdentifier(state->mName);
    }
}

void BlockContactSystem::land(ServerNetworkHandler &owner, Actor &actor, float fallDistance) {
    if (fallDistance <= 0.0f)
        return;

    Vector3i below;
    const BlockState *state = nullptr;
    Level &level = owner.getLevelFor(actor);
    // the game posts it from the feet as the landing block takes the fall
    level.postGameEvent(GameEvents::HIT_GROUND, actor.getPosition(), &actor);
    const Block *block = blockBelow(level, actor.getPosition(), below, state);
    if (block == nullptr) {
        if (state != nullptr)
            owner.getScriptEngine().onCustomBlockFallOn(actor, level, std::string(state->mName), below, fallDistance);
        return;
    }

    const BlockState landed = *state;
    block->onFallOn(owner, actor, below, landed, fallDistance);
}

void BlockContactSystem::tick(ServerNetworkHandler &owner, ServerPlayer &player) {
    if (!player.isSpawned() || player.isDead() || player.isAwaitingDimensionAck())
        return;

    touchBlocks(owner, player, ActorSize{player.getBodyWidth(), player.getPoseHeight()});
}

void BlockContactSystem::tick(ServerNetworkHandler &owner, ServerActor &actor) {
    if (!actor.isAlive() || actor.isProjectile())
        return;

    touchBlocks(owner, actor, actor.getSize());
}

bool BlockContactSystem::touchBlocks(ServerNetworkHandler &owner, Actor &actor, const ActorSize &size) {
    if (!touchInsideBlocks(owner, actor, size))
        return false;

    if (actor.getLastPortalTick() != owner.getCurrentTick())
        actor.tickOutsidePortal();

    return true;
}

bool BlockContactSystem::touchInsideBlocks(ServerNetworkHandler &owner, Actor &actor, const ActorSize &size) {
    Level &level = owner.getLevelFor(actor);
    const Vector3f position = actor.getPosition();
    const float inset = size.mWidth * 0.5f;

    const int32_t minX = (int32_t) std::floor(position.x - inset + BLOCK_CONTACT_TRIM);
    const int32_t maxX = (int32_t) std::floor(position.x + inset - BLOCK_CONTACT_TRIM);
    const int32_t minZ = (int32_t) std::floor(position.z - inset + BLOCK_CONTACT_TRIM);
    const int32_t maxZ = (int32_t) std::floor(position.z + inset - BLOCK_CONTACT_TRIM);
    const int32_t minY = (int32_t) std::floor(position.y + BLOCK_CONTACT_TRIM);
    const int32_t maxY = (int32_t) std::floor(position.y + size.mHeight - BLOCK_CONTACT_TRIM);

    const ServerPlayer *player = actor.isPlayer() ? dynamic_cast<const ServerPlayer *>(&actor) : nullptr;
    // a spectator goes through every block, portals included
    const bool ignoresBlocks = player != nullptr && player->isSpectator();
    for (int32_t x = minX; !ignoresBlocks && x <= maxX; ++x) {
        for (int32_t y = minY; y <= maxY; ++y) {
            for (int32_t z = minZ; z <= maxZ; ++z) {
                if (y < LevelChunk::MIN_Y || y > LevelChunk::MAX_Y)
                    continue;

                // null where no chunk is loaded
                const BlockState *state = level.peekBlockPtr(x, y, z);
                if (state == nullptr || state->mName == BlockNames::AIR)
                    continue;

                const Block *block = VanillaBlocks::fromState(*state);
                if (block == nullptr || !block->hearsActorsInside())
                    continue;

                block->onActorInside(owner, actor, Vector3i(x, y, z), *state);

                if (&owner.getLevelFor(actor) != &level || !actor.isAlive())
                    return false;

                if (player != nullptr && player->isAwaitingDimensionAck())
                    return false;
            }
        }
    }

    ScriptEngine &scripts = owner.getScriptEngine();
    if (!actor.isOnGround()) {
        scripts.onCustomBlockStepOff(actor, level);
        return true;
    }

    Vector3i below;
    const BlockState *state = nullptr;
    const Block *block = blockBelow(level, position, below, state);
    if (block != nullptr)
        block->onStepOn(owner, actor, below, *state);

    if (block == nullptr && state != nullptr && CustomContentRegistry::getInstance().isCustomBlock(state->mName))
        scripts.onCustomBlockStep(actor, level, state->mName, below);
    else
        scripts.onCustomBlockStepOff(actor, level);

    return true;
}
