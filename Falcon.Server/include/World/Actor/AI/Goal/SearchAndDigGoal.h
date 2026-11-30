#pragma once

#include "World/Actor/AI/Goal/BaseMoveToBlockGoal.h"

#include <memory>
#include <string>
#include <vector>

namespace json {
    struct Value;
}

class SearchAndDigGoal : public BaseMoveToBlockGoal {
public:
    struct DigSettings {
        std::vector<std::string> mBlocks;
        std::string mLootTable;
        int32_t mMinDigTicks = 0;
        int32_t mMaxDigTicks = 0;
        int32_t mDropTick = 0;
        float mDropOffset = 0.0f;
        std::shared_ptr<json::Value> mSearchStarted;
        std::shared_ptr<json::Value> mSearchFailed;
        std::shared_ptr<json::Value> mDigStarted;
        std::shared_ptr<json::Value> mDigFailed;
        std::shared_ptr<json::Value> mFound;
        std::shared_ptr<json::Value> mSucceeded;
    };

    SearchAndDigGoal(Settings move, DigSettings dig, const json::Value &component);

    const json::Value *getRebuildKey() const override {
        return mComponent;
    }

    bool canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) override;
    void start(ServerNetworkHandler &owner, MobActor &mob) override;
    void stop(ServerNetworkHandler &owner, MobActor &mob) override;
    void tick(ServerNetworkHandler &owner, MobActor &mob) override;

protected:
    bool isValidTarget(ServerNetworkHandler &owner, MobActor &mob, const Vector3i &position) override;

private:
    DigSettings mDig;
    const json::Value *mComponent;
    int32_t mElapsedTicks = 0;
    int32_t mDigTicks = 0;
    bool mDigging = false;
    bool mFinished = false;
};
