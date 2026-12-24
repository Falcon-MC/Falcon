#pragma once

#include "World/Actor/Mob/Hostile/HostileActor.h"

#include <cstdint>
#include <vector>

// the fuse is the definition's: minecraft:target_nearby_sensor adds minecraft:explode near the target, flint and
// steel adds it through minecraft:interact. The creeper swells while that fuse keeps it ignited
class CreeperActor : public HostileActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:creeper";
    static constexpr int32_t MAX_SWELL = 30;

    using HostileActor::HostileActor;

    ActorSize getSize() const override {
        return definitionSize({0.6f, 1.8f});
    }

    float getDefaultMaxHealth() const override {
        return 20.0f;
    }

    void tick(ServerNetworkHandler &owner) override;

    void onStruckByLightning(ServerNetworkHandler &owner) override;

    void detonate(ServerNetworkHandler &owner, Explosion &explosion, bool breaksBlocks) override;

    Tag saveNbt() const override;

    void loadNbt(const Tag &data) override;

    bool isPowered() const;

    int32_t getSwell() const {
        return mSwell;
    }

    int32_t getSwellDirection() const {
        return mSwellDirection;
    }

    void setSwellDirection(int32_t direction) {
        mSwellDirection = direction;
    }

private:
    void _dropChargedHead(ServerNetworkHandler &owner, const std::vector<int64_t> &candidates);

    int32_t mSwell = 0;
    int32_t mSwellDirection = -1;
    bool mPowered = false;
};
