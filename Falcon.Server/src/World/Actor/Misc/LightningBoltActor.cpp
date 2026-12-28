#include "World/Actor/Misc/LightningBoltActor.h"

#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "World/Actor/ActorClassRegistry.h"
#include "World/Actor/ActorDamageSource.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/LightningRodBlock.h"
#include "World/Level/Block/Systems/FireSystem.h"
#include "World/Level/Block/Systems/RedstoneSystem.h"
#include "World/Level/Level.h"
#include "World/Level/Vibration/GameEvent.h"

#include <algorithm>
#include <cmath>
#include <vector>

FALCON_REGISTER_ACTOR(LightningBoltActor, LightningBoltActor::IDENTIFIER);

namespace {
    const float LIGHTNING_DAMAGE = 5.0f;
    const int LIGHTNING_FIRE_TICKS = 8 * 20;

    // the block under the bolt, or the block a lightning rod there is attached to
    Vector3f lightningStrikeCenter(Level &level, const Vector3i &at) {
        Vector3i struck = RedstoneFace::relative(at, RedstoneFace::DOWN);
        const BlockState *rod = level.peekBlockPtr(at.x, at.y, at.z);
        if (rod != nullptr && LightningRodBlock::matches(rod->mName)) {
            const int facing = std::clamp((int) rod->mStates.getInt("facing_direction", RedstoneFace::UP), 0,
                                          RedstoneFace::COUNT - 1);
            struck = RedstoneFace::relative(at, RedstoneFace::opposite(facing));
        }
        return Vector3f((float) struck.x + 0.5f, (float) struck.y + 0.5f, (float) struck.z + 0.5f);
    }

    bool inReach(const Vector3f &position, const Vector3f &target) {
        const float dx = target.x - position.x;
        const float dy = target.y - position.y;
        const float dz = target.z - position.z;
        return dx * dx + dy * dy + dz * dz <= 9.0f;
    }
}

void LightningBoltActor::strike(ServerNetworkHandler &owner) {
    Level &level = owner.getLevelFor(*this);
    const int64_t boltId = getUniqueId();
    const Vector3f position = getPosition();
    const Vector3i at((int32_t) std::floor(position.x), (int32_t) std::floor(position.y),
                      (int32_t) std::floor(position.z));
    owner.playLevelSound(level, LevelSoundEvent::THUNDER, position);
    owner.playLevelSound(level, LevelSoundEvent::EXPLODE, position);
    level.postGameEvent(GameEvents::LIGHTNING_STRIKE, lightningStrikeCenter(level, at), this);

    const BlockState *struck = level.peekBlockPtr(at.x, at.y, at.z);
    if (struck && LightningRodBlock::matches(struck->mName))
        LightningRodBlock::onLightningHit(owner, level, at);
    FireSystem::igniteFromLightning(owner, level, at);

    // deaths can add drops and experience or remove actors during the strike
    std::vector<int64_t> victims;
    for (const auto &[id, actor]: owner.getActorMap()) {
        if (id != boltId && actor->isAlive() && !actor->isProjectile() && actor->isIn(level)
            && inReach(position, actor->getPosition()))
            victims.push_back(id);
    }

    for (auto &entry: owner.getPlayers()) {
        ServerPlayer &player = entry.second;
        if (!player.isSpawned() || player.isDead() || !player.isIn(level) || !inReach(position, player.getPosition()))
            continue;
        owner.hurt(player, LIGHTNING_DAMAGE,
                   ActorDamageSource::environment("death.attack.lightningBolt", player.getName()));
        if (!player.isDead()) {
            player.setFireTicks(LIGHTNING_FIRE_TICKS);
            player.setOnFire(true);
        }
    }

    for (int64_t id: victims) {
        ServerActor *actor = owner.getActor(id);
        if (!actor || !actor->isAlive() || !actor->isIn(level))
            continue;
        // a mob summoned this tick would otherwise roll its spawn variant after the strike
        if (auto *mob = dynamic_cast<MobActor *>(actor))
            mob->startDefinition(owner);
        actor->onStruckByLightning(owner);
        if (owner.getActor(id) != actor)
            continue;
        owner.damageActor(*actor, LIGHTNING_DAMAGE,
                          ActorDamageSource::environment("death.attack.lightningBolt", actor->getName())
                                  .withDamager(owner.getActor(boltId))
                                  .withoutKnockback());
        if (owner.getActor(id) == actor && actor->isAlive()) {
            actor->setFireTicks(LIGHTNING_FIRE_TICKS);
            actor->setOnFire(true);
        }
    }
}
