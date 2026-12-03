#pragma once

#include "Core/Json/Json.h"
#include "Core/Math/Vector3f.h"
#include "World/Actor/AI/Goal/Goal.h"

#include <memory>
#include <optional>
#include <string>

class ServerPlayer;

class GiveItemsGoal final : public Goal {
public:
    GiveItemsGoal(float speed, float reach, float force, float verticalMultiplier, std::string sound,
                  std::shared_ptr<json::Value> onThrow, bool targetNoteBlock = false);

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;
    void start(ServerNetworkHandler &owner, MobActor &mob) override;
    void tick(ServerNetworkHandler &owner, MobActor &mob) override;
    void stop(ServerNetworkHandler &owner, MobActor &mob) override;

private:
    std::optional<Vector3f> _target(ServerNetworkHandler &owner, MobActor &mob, ServerPlayer *&recipient) const;

    float mSpeed;
    float mReachSquared;
    float mForce;
    float mVerticalMultiplier;
    std::string mSound;
    std::shared_ptr<json::Value> mOnThrow;
    bool mTargetNoteBlock;
    int32_t mTicksUntilUpdate = 0;
};
