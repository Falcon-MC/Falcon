#pragma once

#include "World/Actor/ServerActor.h"

#include <memory>

class Level;
class ServerPlayer;
struct FishingHookState;

class FishingHookActor final : public ServerActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:fishing_hook";

    FishingHookActor(uint64_t runtimeId, const std::string &identifier);

    ActorSize getSize() const override {
        return nominalSizeOr({0.15f, 0.15f});
    }

    void tick(ServerNetworkHandler &owner) override;

    bool isExpired() const override;

    bool shouldSave() const override {
        return false;
    }

    void fillSpawnMetadata(EntityDataMap &metadata) const override;

    // aimed along the angler's view
    void cast(ServerNetworkHandler &owner, ServerPlayer &angler);

    // returns the durability the rod loses
    int32_t retrieve(ServerNetworkHandler &owner, ServerPlayer &angler);

    bool isOwnedBy(const ServerPlayer &player) const;

protected:
    void _transferLevelEntityState(entt::handle destination) const override;
    void _commitLevelEntityState() noexcept override;
    void _detachLevelEntityState() noexcept override;

private:
    ServerPlayer *_findAngler(ServerNetworkHandler &owner) const;

    bool _anglerKeepsHook(const ServerPlayer &angler) const;

    void _tickHooked(ServerNetworkHandler &owner);

    void _move(ServerNetworkHandler &owner, Level &level, float waterFraction);

    void _tryHookActor(ServerNetworkHandler &owner, const Vector3f &from, const Vector3f &to);

    void _tickCatching(ServerNetworkHandler &owner, Level &level, const ServerPlayer &angler);

    int32_t _catchRate(Level &level) const;

    void _startLuring(ServerNetworkHandler &owner, const ServerPlayer &angler);

    // false when a listener keeps the catch in the water
    bool _allowReel(ServerNetworkHandler &owner, ServerPlayer &angler, Actor *hooked);

    void _catch(ServerNetworkHandler &owner, ServerPlayer &angler);

    void _pullTowards(ServerNetworkHandler &owner, Actor &target, const ServerPlayer &angler) const;

    float _waterFraction(Level &level) const;

    void _setHooked(ServerNetworkHandler &owner, int64_t uniqueId);

    void _sendFishData(ServerNetworkHandler &owner, float x, float z, const float *angle);

    std::shared_ptr<FishingHookState> mDetachedFishingState;
    FishingHookState *const mFishingState;
};
