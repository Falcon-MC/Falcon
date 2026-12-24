#pragma once

#include <cstdint>

class MobActor;
class MoveControl;

class BodyControl {
public:
    // turns the body towards the yaw or the head; the yaw is the move control's
    void tick(MobActor &mob);

    // TODO: the game turns the yaw in the move control; gone once Falcon's does
    static void faceMove(MobActor &mob, const MoveControl &moveControl);

private:
    // where the head was when the body last had no reason to wait, and for how many ticks it has kept near it
    float mStableHeadYaw = 0.0f;
    int32_t mStableTicks = 0;
};
