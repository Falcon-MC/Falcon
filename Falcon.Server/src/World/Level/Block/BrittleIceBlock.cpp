#include "World/Level/Block/BrittleIceBlock.h"

#include "Core/Math/VectorMath.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/LevelEventPacket.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "Protocol/Types/ItemStack.h"
#include "World/Actor/Misc/ArmorStandActor.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/Systems/RedstoneSystem.h"
#include "World/Level/Level.h"
#include "World/Level/Vibration/GameEvent.h"

#include <string_view>

FALCON_REGISTER_BLOCK(BrittleIceBlock, 135);

namespace {
    constexpr int32_t CRACK_COOLDOWN_TICKS = 24;
    constexpr int32_t MAX_AGE = 3;

    bool canCrack(const Actor &actor, const Level &level) {
        if (actor.isRiding())
            return false;
        if (const auto *player = dynamic_cast<const ServerPlayer *>(&actor))
            return !player->isSpectator();

        if (!level.getGameRules().getBool("mobgriefing"))
            return false;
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
    if (!canCrack(actor, level))
        return;

    LiquidPhysicsSystem &ticks = level.getLiquidPhysics();
    const int32_t age = state.mStates.getInt("age", 0);
    if (age > 0 && ticks.hasTickAt(position, this))
        return;

    const Vector3f center = VectorMath::centerOf(position);
    if (age >= MAX_AGE) {
        const BlockState broken = state;
        level.postGameEvent(GameEvents::BLOCK_DESTROY, center, &actor, &broken);
        BlockActionHandler::destroyBlock(owner, level, position, broken, false, ItemStack::air(), &actor);
        owner.playBlockSound(level, LevelSoundEvent::BREAK, center, broken.getHash());
        return;
    }

    Tag states = state.mStates;
    states.putInt("age", age + 1);
    const BlockState cracked(state.mName, states);
    level.setBlock(position, cracked, false);
    // a queued tick only releases the cooldown: another footstep must advance the crack
    ticks.queueTick(position, this, CRACK_COOLDOWN_TICKS);
    level.postGameEvent(GameEvents::BLOCK_CHANGE, center, &actor, &cracked);

    const int32_t hash = cracked.getHash();
    owner.playBlockSound(level, LevelSoundEvent::CRACK, center, hash);
    if (age == 0) {
        LevelEventPacket particles;
        particles.mEventId = LevelEventPacket::Event::ParticlePunchBlock;
        particles.mPosition = center;
        particles.mData = hash;
        particles.mBlockFace = RedstoneFace::UP;
        BlockActionHandler::broadcastToViewers(owner, level, center, particles);
    }
}
