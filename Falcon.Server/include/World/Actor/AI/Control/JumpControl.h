#pragma once

#include <cstdint>
#include <optional>

class MobActor;
class ServerNetworkHandler;

// holds one wish, to jump: the travel of the next tick decides what it gives on the ground and in a liquid
class JumpControl {
public:
    static constexpr int32_t JUMP_COOL_DOWN = 10;

    void jump();

    // for a ledge of this height: the travel steps over the low ones without a jump
    void jump(float height);

    // with a power of its own in place of the mob's, as the skips of minecraft:jump.dynamic
    void hop(float power);

    bool isCoolingDown() const {
        return mCoolDown <= JUMP_COOL_DOWN;
    }

    float getPower(const MobActor &mob) const;

    void tick(ServerNetworkHandler &owner, MobActor &mob);

private:
    int32_t mCoolDown = JUMP_COOL_DOWN + 1;
    std::optional<float> mPower;
    bool mJumping = false;
};
