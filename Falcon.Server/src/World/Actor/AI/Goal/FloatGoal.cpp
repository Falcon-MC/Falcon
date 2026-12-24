#include "World/Actor/AI/Goal/FloatGoal.h"

#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "Network/ServerNetworkHandler.h"

#include <random>

namespace {
    std::mt19937 &floatRandom() {
        static std::mt19937 generator(std::random_device{}());
        return generator;
    }
}

FloatGoal::FloatGoal(uint8_t controlFlags, float chance) : mChance(chance) {
    setRequiredControlFlags(controlFlags == 0 ? (uint8_t) GoalControlFlag::Move : controlFlags);
}

bool FloatGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    const LiquidContact contact =
            LiquidBlocksFetch::at(owner.getLevelFor(mob), mob.getPosition(), false, mob.getSize().mHeight);
    return contact.water || contact.lava;
}

void FloatGoal::tick(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    if (std::uniform_real_distribution<float>(0.0f, 1.0f)(floatRandom()) < mChance)
        mob.getJumpControl().jump();
}
