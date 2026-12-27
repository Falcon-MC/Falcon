#include "World/Level/Block/BrittleIceBlock.h"

#include "Core/Math/VectorMath.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "World/Actor/Misc/ArmorStandActor.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Level.h"
#include "World/Level/Vibration/GameEvent.h"

#include <string_view>

FALCON_REGISTER_BLOCK(BrittleIceBlock, 135);

namespace {
    constexpr int32_t CRACK_COOLDOWN_TICKS = 24;
    constexpr int32_t MAX_AGE = 3;
    constexpr int32_t LEVEL_EVENT_PARTICLES_DESTROY_BLOCK_NO_SOUND = 2021;
    const char *AGE = "age";

    // mob griefing holds back players too: the game asks it of every actor
    bool canCrack(const Actor &actor, const Level &level) {
        if (actor.isRiding() || !level.getGameRules().getBool("mobgriefing"))
            return false;
        if (const auto *player = dynamic_cast<const ServerPlayer *>(&actor))
            return !player->isSpectator();

        if (const auto *mob = dynamic_cast<const MobActor *>(&actor)) {
            if (mob->getComponent("minecraft:can_stand_on_brittle_ice") != nullptr)
                return false;

            // the embedded definitions predate the two vanilla immunities
            const std::string_view identifier = mob->getIdentifier();
            return identifier != "minecraft:frostbite" && identifier != "minecraft:stray";
        }
        return dynamic_cast<const ArmorStandActor *>(&actor) != nullptr;
    }
}

bool BrittleIceBlock::matches(const std::string &identifier) {
    return identifier == BlockNames::BRITTLE_ICE;
}

void BrittleIceBlock::onStepOn(ServerNetworkHandler &owner, Actor &actor, const Vector3i &position,
                               const BlockState &state) const {
    Level &level = owner.getLevelFor(actor);
    LiquidPhysicsSystem &ticks = level.getLiquidPhysics();
    // any tick queued here holds the next crack back, whatever its block or the age
    if (!canCrack(actor, level) || ticks.hasTickAt(position))
        return;

    const int32_t age = state.mStates.getInt(AGE, 0);
    if (level.isSpawnProtected(position))
        return;
    crack(owner, level, position, state, true);

    const bool broken = !matches(level.getBlockState(position.x, position.y, position.z).mName);
    const int32_t uncracked = getNetworkHash();
    if (age == 0 || broken)
        owner.broadcastLevelEvent(level, LEVEL_EVENT_PARTICLES_DESTROY_BLOCK_NO_SOUND, VectorMath::centerOf(position),
                                  uncracked);
    // at the block's corner, not its center
    const Vector3f corner((float) position.x, (float) position.y, (float) position.z);
    owner.playBlockSound(level, broken ? LevelSoundEvent::BREAK : LevelSoundEvent::CRACK, corner, uncracked);
    // a queued tick only releases the cooldown, queued even once the ice broke
    ticks.queueTick(position, this, CRACK_COOLDOWN_TICKS);
}

// only the block the actor stands on passes the break on: each brittle neighbour cracks or breaks once
void BrittleIceBlock::crack(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                            const BlockState &state, bool source) const {
    // a copy: `state` may be the chunk's own, which the change below overwrites
    const BlockState previous = state;
    const int32_t age = previous.mStates.getInt(AGE, 0);
    const Vector3f center = VectorMath::centerOf(position);
    if (age < MAX_AGE) {
        Tag states = previous.mStates;
        states.putInt(AGE, age + 1);
        level.setBlock(position, BlockState(previous.mName, states), true);
        level.postGameEvent(GameEvents::BLOCK_CHANGE, center, nullptr, &previous);
        return;
    }

    // brittle ice drops nothing without a tool and leaves air
    level.setBlock(position, BlockState(BlockNames::AIR), true);
    level.postGameEvent(GameEvents::BLOCK_DESTROY, center, nullptr, &previous);
    if (!source)
        return;

    // up, down, north, south, west, east
    const Vector3i sides[] = {Vector3i(position.x, position.y + 1, position.z),
                              Vector3i(position.x, position.y - 1, position.z),
                              Vector3i(position.x, position.y, position.z - 1),
                              Vector3i(position.x, position.y, position.z + 1),
                              Vector3i(position.x - 1, position.y, position.z),
                              Vector3i(position.x + 1, position.y, position.z)};
    for (const Vector3i &side: sides) {
        if (level.isSpawnProtected(side))
            continue;
        const BlockState neighbour = level.getBlockState(side.x, side.y, side.z);
        if (!matches(neighbour.mName))
            continue;

        crack(owner, level, side, neighbour, false);
        if (neighbour.mStates.getInt(AGE, 0) == 0 || !matches(level.getBlockState(side.x, side.y, side.z).mName))
            owner.broadcastLevelEvent(level, LEVEL_EVENT_PARTICLES_DESTROY_BLOCK_NO_SOUND, VectorMath::centerOf(side),
                                      getNetworkHash());
    }
}
