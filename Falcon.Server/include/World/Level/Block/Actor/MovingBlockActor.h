#pragma once

#include "World/Level/Block/Actor/BlockActor.h"

#include <memory>
#include <optional>

// holds the block a piston moves, and the block actor of that block, until it lands
class MovingBlockActor final : public BlockActor {
public:
    static constexpr const char *BLOCK_ACTOR_ID = "MovingBlock";

    const char *getBlockActorId() const override {
        return BLOCK_ACTOR_ID;
    }

    Tag saveNbt() const override;

    void loadNbt(const Tag &data, const PacketCodecContext &context) override;

    Tag getSpawnCompound() const override;

    // its piston lands it; one whose piston is gone lands by itself
    bool tick(ServerNetworkHandler &owner) override;

    void carry(const BlockState &block, std::unique_ptr<BlockActor> actor, const Vector3i &piston, bool expanding);

    // puts the carried block in the place of the moving block; false when something else stands there by now
    static bool land(ServerNetworkHandler &owner, Level &level, const Vector3i &position);

private:
    BlockState mCarried;
    Vector3i mPiston;
    bool mExpanding = false;
    std::unique_ptr<BlockActor> mCarriedActor;
    // read from a saved world: made into a block actor where it lands
    std::optional<Tag> mSavedActor;
};
