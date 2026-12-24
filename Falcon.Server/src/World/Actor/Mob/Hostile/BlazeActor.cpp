#include "World/Actor/Mob/Hostile/BlazeActor.h"

#include "World/Actor/AI/Control/LookControl.h"
#include "World/Actor/ActorClassRegistry.h"

#include <cmath>
#include <random>

FALCON_REGISTER_ACTOR(BlazeActor, BlazeActor::IDENTIFIER);

namespace {
    const int32_t HOVER_OFFSET_TICKS = 100;
    const float HOVER_OFFSET_MEAN = 0.5f;
    const float HOVER_OFFSET_SPREAD = 3.0f;
    const float HOVER_MARGIN = 0.05f;
    const float HOVER_SPEED = 0.1f;
    const float FALL_KEEP = 0.6f;

    std::mt19937 &blazeRandom() {
        static std::mt19937 generator(std::random_device{}());
        return generator;
    }
}

void BlazeActor::tickMovement(ServerNetworkHandler &owner) {
    _hover(owner);
    HostileActor::tickMovement(owner);
}

void BlazeActor::_hover(ServerNetworkHandler &owner) {
    if (--mHoverTicks <= 0) {
        mHoverTicks = HOVER_OFFSET_TICKS;
        mHoverOffset = std::normal_distribution<float>(HOVER_OFFSET_MEAN, HOVER_OFFSET_SPREAD)(blazeRandom());
    }

    Vector3f motion = getMotion();
    if (const Actor *target = getTarget(owner)) {
        const float gap = LookControl::headOf(*target).y - (LookControl::headOf(*this).y + mHoverOffset);
        motion.y = std::fabs(gap) <= HOVER_MARGIN ? 0.0f : std::copysign(HOVER_SPEED, gap);
    } else if (!isOnGround() && motion.y < 0.0f) {
        motion.y *= FALL_KEEP;
    }
    setMotion(motion);
}
