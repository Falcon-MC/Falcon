#include "World/Actor/AI/Control/JumpControl.h"

#include "World/Actor/Mob/MobActor.h"

void JumpControl::jump() {
    mJumping = true;
    mPower.reset();
}

void JumpControl::jump(float height) {
    if (height > PhysicsComponent::LIVING_STEP_HEIGHT)
        jump();
}

void JumpControl::hop(float power) {
    mJumping = true;
    mPower = power;
}

float JumpControl::getPower(const MobActor &mob) const {
    return mPower.value_or(mob.getJumpPower());
}

void JumpControl::tick(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    mCoolDown = mJumping ? 0 : mCoolDown + 1;
    mob.setJumping(mJumping);
    mJumping = false;
}
