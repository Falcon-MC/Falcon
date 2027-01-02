#pragma once

#include "World/Actor/ServerActor.h"

#include <cstdint>

class PrimedTntActor : public ServerActor {
public:
    static const char *IDENTIFIER;

    static const float GRAVITY;
    static const float DRAG;
    static const float SIZE;
    static constexpr float BASE_OFFSET = 0.49f;
    static const double EXPLOSION_Y_OFFSET;
    static const double EXPLOSION_SIZE;
    static const int32_t DEFAULT_FUSE = 80;
    static const int32_t FUSE_SYNC_INTERVAL = 5;

    PrimedTntActor(uint64_t runtimeId, int32_t fuse);

    void tick(ServerNetworkHandler &owner) override;

    void setFuse(int32_t fuse) {
        mFuse = fuse;
    }

    // it goes off on its next tick
    bool isAboutToExplode() const {
        return mFuse <= 1;
    }

    void setAllowUnderwater(bool allow) {
        mAllowUnderwater = allow;
    }

    bool explodesUnderwater() const override {
        return mAllowUnderwater;
    }

    // the box it moves with is the one blasts and blocks see
    ActorSize getSize() const override {
        return nominalSizeOr({SIZE, SIZE});
    }

    float getBaseOffset() const override {
        return BASE_OFFSET;
    }

    bool isInvulnerable() const override {
        return true;
    }

    bool isPushable() const override {
        return false;
    }

    bool isExpired() const override {
        return mExpired;
    }

    bool shouldSave() const override {
        return !mExpired;
    }

    void fillSpawnMetadata(EntityDataMap &metadata) const override;

    Tag saveNbt() const override;

    void loadNbt(const Tag &data) override;

private:
    void _explode(ServerNetworkHandler &owner);

    EntityDataEntry _fuseEntry() const;

    int32_t mFuse;
    bool mExpired = false;
    bool mAllowUnderwater = false;
};
