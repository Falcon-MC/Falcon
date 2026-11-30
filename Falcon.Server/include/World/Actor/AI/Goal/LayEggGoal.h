#pragma once

#include "World/Actor/AI/Goal/BaseMoveToBlockGoal.h"

#include <memory>
#include <string>
#include <vector>

namespace json {
    struct Value;
}

class LayEggGoal : public BaseMoveToBlockGoal {
public:
    LayEggGoal(Settings movement, std::string egg, std::vector<std::string> supports, int32_t layTicks,
               std::string sound, std::shared_ptr<json::Value> onLay, bool animate = true);

    bool canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) override;
    void start(ServerNetworkHandler &owner, MobActor &mob) override;
    void stop(ServerNetworkHandler &owner, MobActor &mob) override;
    void tick(ServerNetworkHandler &owner, MobActor &mob) override;

protected:
    bool isValidTarget(ServerNetworkHandler &owner, MobActor &mob, const Vector3i &position) override;

private:
    std::string mEgg;
    std::vector<std::string> mSupports;
    int32_t mLayTicks;
    std::string mSound;
    std::shared_ptr<json::Value> mOnLay;
    bool mAnimate;
    int32_t mElapsedTicks = 0;
    bool mFinished = false;
};
