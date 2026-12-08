#include "World/Actor/FreezingSystem.h"

#include "Protocol/Types/StartGameTypes.h"

#include "World/Actor/ActorDamageSource.h"
#include "World/Actor/ServerActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"

#include <cmath>

bool FreezingSystem::isSuppressed(Level &level, const Actor &actor) {
    // spectators always thaw
    const auto *player = dynamic_cast<const ServerPlayer *>(&actor);
    if (player != nullptr && player->isSpectator())
        return true;
    // a burning actor thaws until the fire goes out
    if (actor.isOnFire())
        return true;
    bool suppressed = FreezingMobEffect::isProtected(actor) || FreezingMobEffect::isImmune(actor);
    const auto *serverActor = dynamic_cast<const ServerActor *>(&actor);
    const ActorSize size = serverActor != nullptr ? serverActor->getSize() : ActorSize{0.6f, 1.8f};
    const Vector3f position = actor.getPosition();
    for (int x = (int) std::floor(position.x - size.mWidth * 0.5f);
         !suppressed && x <= (int) std::floor(position.x + size.mWidth * 0.5f - 0.001f); ++x) {
        for (int z = (int) std::floor(position.z - size.mWidth * 0.5f);
             !suppressed && z <= (int) std::floor(position.z + size.mWidth * 0.5f - 0.001f); ++z) {
            for (int y = (int) std::floor(position.y);
                 !suppressed && y <= (int) std::floor(position.y + size.mHeight - 0.001f); ++y) {
                for (int layer = 0; layer < 2; ++layer) {
                    const BlockState *state = level.peekBlockPtr(x, y, z, layer);
                    const Block *block = state == nullptr ? nullptr : VanillaBlocks::fromIdentifier(state->mName);
                    if (block != nullptr && block->suppressesFreezing()) {
                        suppressed = true;
                        break;
                    }
                }
            }
        }
    }
    return suppressed;
}

// the same blocks as the game, its box trimmed by 0.001 on every side
bool FreezingSystem::isInFreezingBlock(Level &level, const Actor &actor) {
    const auto *serverActor = dynamic_cast<const ServerActor *>(&actor);
    const ActorSize size = serverActor != nullptr ? serverActor->getSize() : ActorSize{0.6f, 1.8f};
    const Vector3f position = actor.getPosition();
    const int minX = (int) std::floor(position.x - size.mWidth * 0.5f + 0.001f);
    const int maxX = (int) std::floor(position.x + size.mWidth * 0.5f - 0.001f);
    const int minY = (int) std::floor(position.y + 0.001f);
    const int maxY = (int) std::floor(position.y + size.mHeight - 0.001f);
    const int minZ = (int) std::floor(position.z - size.mWidth * 0.5f + 0.001f);
    const int maxZ = (int) std::floor(position.z + size.mWidth * 0.5f - 0.001f);
    for (int x = minX; x <= maxX; ++x) {
        for (int z = minZ; z <= maxZ; ++z) {
            for (int y = minY; y <= maxY; ++y) {
                const BlockState *state = level.peekBlockPtr(x, y, z);
                const Block *block = state == nullptr ? nullptr : VanillaBlocks::fromState(*state);
                if (block != nullptr && block->freezesActorsInside())
                    return true;
            }
        }
    }
    return false;
}

void FreezingSystem::tick(ServerNetworkHandler &owner, Actor &actor) {
    if (!actor.isAlive() || !actor.canFreeze())
        return;
    const bool effect = actor.hasEffect(MobEffectId::Freezing);
    // the contact pass flags actors touching powder snow: only those need the trimmed scan
    const bool touched = actor.touchedFreezingBlock(owner.getCurrentTick());
    if (!effect && !touched && actor.getEffects().getFreezingTicks() == 0)
        return;
    Level &level = owner.getLevelFor(actor);
    const bool freezingBlock = !effect && touched && isInFreezingBlock(level, actor);

    // the effect or a freezing block climbs; immunity, warm armor and heat thaw
    const bool rising = (effect || freezingBlock) && !isSuppressed(level, actor);
    const float damage = actor.getEffects().advanceFreezing(rising);
    if (damage <= 0.0f || !level.getGameRules().getBool("freezedamage"))
        return;
    const ActorDamageSource source =
            ActorDamageSource::environment("death.attack.freeze", actor.getName()).withoutArmor();
    if (auto *player = dynamic_cast<ServerPlayer *>(&actor))
        owner.hurt(*player, damage, source);
    else if (auto *mob = dynamic_cast<ServerActor *>(&actor))
        owner.damageActor(*mob, damage, source);
}
