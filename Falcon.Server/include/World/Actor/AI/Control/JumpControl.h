#pragma once

#include <optional>

class MobActor;
class ServerNetworkHandler;

// holds one wish, to jump: the travel of the next tick decides what it gives on the ground and in a liquid
class JumpControl {
public:
    void jump();

    // with a power of its own in place of the mob's, as the skips of minecraft:jump.dynamic
    void hop(float power);

    float getPower(const MobActor &mob) const;

    void tick(ServerNetworkHandler &owner, MobActor &mob);

private:
    std::optional<float> mPower;
    bool mJumping = false;
};
