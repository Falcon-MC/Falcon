#include "World/Actor/Misc/LightningBoltActor.h"

#include "Core/Math/VectorMath.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "World/Actor/ActorClassRegistry.h"
#include "World/Actor/ActorDamageSource.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/LightningRodBlock.h"
#include "World/Level/Block/Systems/RedstoneSystem.h"
#include "World/Level/Level.h"
#include "World/Level/Vibration/GameEvent.h"

#include <algorithm>
#include <cmath>

FALCON_REGISTER_ACTOR(LightningBoltActor, LightningBoltActor::IDENTIFIER);

namespace {
    const float RADIUS = 3.0f;
    const float DAMAGE = 5.0f;
    const int FIRE_TICKS = 8 * 20;

    // the block under the bolt, or the block a lightning rod there is attached to
    Vector3f lightningStrikeCenter(Level &level, const Vector3f &position) {
        const Vector3i at((int32_t) std::floor(position.x), (int32_t) std::floor(position.y),
                          (int32_t) std::floor(position.z));
        Vector3i struck = RedstoneFace::relative(at, RedstoneFace::DOWN);
        const BlockState *rod = level.peekBlockPtr(at.x, at.y, at.z);
        if (rod != nullptr && LightningRodBlock::matches(rod->mName)) {
            const int facing = std::clamp((int) rod->mStates.getInt("facing_direction", RedstoneFace::UP), 0,
                                          RedstoneFace::COUNT - 1);
            struck = RedstoneFace::relative(at, RedstoneFace::opposite(facing));
        }
        return VectorMath::centerOf(struck);
    }
}

void LightningBoltActor::onSpawn(ServerNetworkHandler &owner) {
    setProjectile(true);
    Level &level = owner.getLevelFor(*this);
    const Vector3f position = getPosition();
    owner.playLevelSound(level, LevelSoundEvent::THUNDER, position);
    owner.playLevelSound(level, LevelSoundEvent::EXPLODE, position);
    level.postGameEvent(GameEvents::LIGHTNING_STRIKE, lightningStrikeCenter(level, position), this);

    for (auto &entry: owner.getPlayers()) {
        ServerPlayer &player = entry.second;
        if (!player.isSpawned() || player.isDead() || !player.isIn(level)
            || VectorMath::distanceSquared(player.getPosition(), position) > RADIUS * RADIUS)
            continue;

        owner.hurt(player, DAMAGE, ActorDamageSource::environment("death.attack.lightningBolt", player.getName()));
        player.setFireTicks(FIRE_TICKS);
        player.setOnFire(true);
    }

    owner.forEachActorNear(position, RADIUS, [&](ServerActor &actor) {
        if (!actor.isAlive() || actor.isProjectile() || !actor.isIn(level)
            || VectorMath::distanceSquared(actor.getPosition(), position) > RADIUS * RADIUS)
            return;

        // a mob summoned this tick would otherwise roll its spawn variant after the strike
        if (auto *mob = dynamic_cast<MobActor *>(&actor))
            mob->startDefinition(owner);
        actor.onStruckByLightning(owner);
        owner.damageActor(actor, DAMAGE,
                          ActorDamageSource::environment("death.attack.lightningBolt", actor.getName())
                                  .withDamager(this)
                                  .withoutKnockback());
        actor.setFireTicks(FIRE_TICKS);
        actor.setOnFire(true);
    });
}
