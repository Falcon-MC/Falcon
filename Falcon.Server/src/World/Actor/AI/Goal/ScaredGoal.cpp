#include "World/Actor/AI/Goal/ScaredGoal.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Level.h"

ScaredGoal::ScaredGoal(int32_t soundDelay, int32_t soundInterval)
        : mSoundDelay(soundDelay), mSoundInterval(soundInterval) {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Move | (uint8_t) GoalControlFlag::Look);
}

bool ScaredGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    Level &level = owner.getLevelFor(mob);
    return level.isThundering() && !LiquidBlocksFetch::at(level, mob.getPosition()).water;
}

void ScaredGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    mUntilSound = mSoundDelay;
    mob.getNavigation().stop(mob);
    mob.getLookControl().clear();
    mob.getFlags().set(ActorFlag::Scared, true);
    owner.syncActorFlags(mob);
}

void ScaredGoal::stop(ServerNetworkHandler &owner, MobActor &mob) {
    mob.getFlags().set(ActorFlag::Scared, false);
    owner.syncActorFlags(mob);
}

void ScaredGoal::tick(ServerNetworkHandler &owner, MobActor &mob) {
    if (mSoundInterval > 0 && --mUntilSound <= 0) {
        mUntilSound = mSoundInterval;
        mob.playDefinitionSound(owner, "scared");
    }
}
