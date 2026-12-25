#include "World/Actor/AI/Goal/FloatGoal.h"

#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/RideSystem.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"

#include <random>

namespace {
    std::mt19937 &floatRandom() {
        static std::mt19937 generator(std::random_device{}());
        return generator;
    }
}

FloatGoal::FloatGoal(const Settings &settings) : mSettings(settings) {
    setRequiredControlFlags(settings.mControlFlags);
}

bool FloatGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    const LiquidContact contact =
            LiquidBlocksFetch::at(owner.getLevelFor(mob), mob.getPosition(), false, mob.getSize().mHeight);
    if (!contact.water && !contact.lava)
        return false;

    // a pet told to sit gets up to swim
    if (mob.isSitting())
        mob.setSitting(owner, false);
    return true;
}

void FloatGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    (void) mob;
    mSubmergedTicks = 0;
}

void FloatGoal::tick(ServerNetworkHandler &owner, MobActor &mob) {
    _swimUp(mob);
    _dropRiders(owner, mob);
}

void FloatGoal::tickSteered(ServerNetworkHandler &owner, MobActor &mob) {
    if (canUse(owner, mob))
        _swimUp(mob);
    _dropRiders(owner, mob);
}

void FloatGoal::_swimUp(MobActor &mob) {
    const bool sinks = mSettings.mSinksWithPassengers && mob.hasPassengers();
    if (std::uniform_real_distribution<float>(0.0f, 1.0f)(floatRandom()) < mSettings.mChance && !sinks)
        mob.getJumpControl().jump();
}

void FloatGoal::_dropRiders(ServerNetworkHandler &owner, MobActor &mob) {
    if (!mob.hasPassengers() || !mob.isHeadInWater(owner.getLevelFor(mob))) {
        mSubmergedTicks = 0;
        return;
    }
    if (mSubmergedTicks++ < mSettings.mTicksToDismount)
        return;

    mSubmergedTicks = 0;
    RideSystem::ejectAll(owner, mob);
}
