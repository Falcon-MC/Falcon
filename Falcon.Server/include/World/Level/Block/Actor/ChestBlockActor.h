#pragma once

#include "World/Level/Block/Actor/BlockActor.h"
#include "World/Level/Block/Inventory/ChestInventory.h"

#include <memory>
#include <optional>

class ChestBlockActor final : public BlockActor {
public:
    static constexpr const char *BLOCK_ACTOR_ID = "Chest";

    const char *getBlockActorId() const override {
        return BLOCK_ACTOR_ID;
    }

    Tag saveNbt() const override;

    Tag getSpawnCompound() const override;

    void loadNbt(const Tag &data, const PacketCodecContext &context) override;

    bool isPaired() const {
        return mPaired;
    }

    const Vector3i &getPairPosition() const {
        return mPairPosition;
    }

    static std::optional<Vector3i> savedPairOffset(const Tag &data, const Vector3i &origin, const Vector3i &local);

    static void setSavedPair(Tag &data, const std::optional<Vector3i> &position);

    void pairWith(ChestBlockActor &other);

    void unpair();

    // the game's force close: nobody counts as looking in any more, the lid shuts and the pair splits
    void forceClose();

    void onRemoved() override;

    void onPistonMove() override;

    // both halves of a double chest
    void animateLid(ServerNetworkHandler &owner, bool open);

    ChestBlockActor *getPair() const;

    ChestBlockActor *getPrimary();

    Container *getContainer() override;

    void addViewer();

    void removeViewer();

    int getViewerCount() const;

    ChestInventory &getInventory() {
        return mInventory;
    }

    const ChestInventory &getInventory() const {
        return mInventory;
    }

private:
    ChestInventory mInventory;
    std::unique_ptr<DoubleChestInventory> mDoubleInventory;
    int mViewers = 0;
    bool mPaired = false;
    bool mPairLead = false;
    // saved and sent once a pair splits: a client drops the pairing it holds only when told
    bool mForceUnpair = false;
    Vector3i mPairPosition;
};
