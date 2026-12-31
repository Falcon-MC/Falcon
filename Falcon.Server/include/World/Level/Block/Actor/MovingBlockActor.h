#pragma once

#include "World/Level/Block/Actor/BlockActor.h"

#include <optional>

class MovingBlockActor final : public BlockActor {
public:
    static constexpr const char *BLOCK_ACTOR_ID = "MovingBlock";

    const char *getBlockActorId() const override {
        return BLOCK_ACTOR_ID;
    }

    Tag saveNbt() const override;

    void loadNbt(const Tag &data, const PacketCodecContext &context) override;

    Tag getSpawnCompound() const override;

    // one read from a world saved in the middle of a move has no piston to finish it: it lands by itself
    bool tick(ServerNetworkHandler &owner) override;

    void carry(const BlockState &block, const Vector3i &piston, bool expanding);

private:
    BlockState mCarried;
    Vector3i mPiston;
    bool mExpanding = false;
    // the block actor of the block it carries
    std::optional<Tag> mCarriedActor;
};
