#pragma once

#include "World/Actor/Mob/Passive/PassiveActor.h"

#include <array>

class FoxActor : public PassiveActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:fox";

    using PassiveActor::PassiveActor;

    bool onInteract(ServerNetworkHandler &owner, ServerPlayer &player) override;

    Tag saveNbt() const override;

    void loadNbt(const Tag &data) override;

    void inheritTrust(const FoxActor &firstParent, const FoxActor *secondParent);

    bool trusts(const Actor &actor) const;

    ActorSize getSize() const override {
        return definitionSize({0.6f, 0.7f});
    }

    float getDefaultMaxHealth() const override {
        return 10.0f;
    }

    MobOffsets getOffsets() const override {
        return ANIMAL_OFFSETS;
    }

private:
    std::array<int64_t, 2> mTrustedPlayers{};
    int64_t mFedBy = 0;
};
