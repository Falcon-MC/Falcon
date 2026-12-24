#include "World/Actor/Mob/Component/MobDance.h"

#include "Core/Math/VectorMath.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Block/Actor/JukeboxBlockActor.h"
#include "World/Level/Level.h"

#include <cmath>

namespace {
    const int32_t MUSIC_CHECK_TICKS = 10;
}

bool MobDance::hearsMusic(Level &level, const MobActor &mob, float range) {
    const Vector3f &position = mob.getPosition();
    const int32_t minX = (int32_t) std::floor(position.x - range) >> 4;
    const int32_t maxX = (int32_t) std::floor(position.x + range) >> 4;
    const int32_t minZ = (int32_t) std::floor(position.z - range) >> 4;
    const int32_t maxZ = (int32_t) std::floor(position.z + range) >> 4;
    bool playing = false;
    for (int32_t x = minX; x <= maxX && !playing; ++x) {
        for (int32_t z = minZ; z <= maxZ && !playing; ++z) {
            level.getBlockActors().forEachInChunk(x, z, [&](BlockActor &blockActor) {
                const auto *jukebox = dynamic_cast<const JukeboxBlockActor *>(&blockActor);
                playing = playing || (jukebox != nullptr && jukebox->isPlaying()
                          && VectorMath::distanceSquared(position, VectorMath::centerOf(jukebox->getPosition()))
                             <= range * range);
            });
        }
    }
    return playing;
}

void MobDance::tick(ServerNetworkHandler &owner, MobActor &mob, float range) {
    if (!mob.isAlive() || (owner.getCurrentTick() + mob.getRuntimeId()) % MUSIC_CHECK_TICKS != 0)
        return;

    const bool dancing = hearsMusic(owner.getLevelFor(mob), mob, range);
    if (dancing == mob.getFlags().get(ActorFlag::Dancing))
        return;
    mob.getFlags().set(ActorFlag::Dancing, dancing);
    owner.syncActorFlags(mob);
}
