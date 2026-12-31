#pragma once

#include <cstdint>

class ItemStack;
class MobActor;
class ServerNetworkHandler;

class MobAdmiration {
public:
    bool isAdmiring() const {
        return mTicks > 0;
    }

    // nothing left to count down, to barter or to take up again
    bool isIdle() const {
        return mTicks <= 0 && !mReadyToBarter && !mResume;
    }

    bool canAdmire(ServerNetworkHandler &owner, const MobActor &mob) const;

    void start(ServerNetworkHandler &owner, MobActor &mob, const ItemStack &item, bool barter);

    void tick(ServerNetworkHandler &owner, MobActor &mob);

    // the countdown is not saved: a loaded mob admires its off hand item again from the start
    void resumeAfterLoad() {
        mResume = true;
    }

    void abort(ServerNetworkHandler &owner, MobActor &mob);

    bool isReadyToBarter() const {
        return mReadyToBarter;
    }

    void barter(ServerNetworkHandler &owner, MobActor &mob);

private:
    void _finish(ServerNetworkHandler &owner, MobActor &mob);

    void _resume(ServerNetworkHandler &owner, MobActor &mob);

    int32_t mTicks = 0;
    bool mBarter = false;
    bool mReadyToBarter = false;
    bool mResume = false;
};
