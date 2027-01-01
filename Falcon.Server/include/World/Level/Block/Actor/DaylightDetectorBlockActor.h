#pragma once

#include "World/Level/Block/Actor/BlockActor.h"

// reads the light for its block, every time the clock of the day passes a multiple of 20
class DaylightDetectorBlockActor final : public BlockActor {
public:
    static constexpr const char *BLOCK_ACTOR_ID = "DaylightDetector";

    const char *getBlockActorId() const override {
        return BLOCK_ACTOR_ID;
    }

    Tag saveNbt() const override;

    void loadNbt(const Tag &data, const PacketCodecContext &context) override;

    bool tick(ServerNetworkHandler &owner) override;
};
