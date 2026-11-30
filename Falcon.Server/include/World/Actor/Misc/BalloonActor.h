#pragma once

#include "World/Actor/ServerActor.h"

#include <cstdint>

class MobActor;

// Education Edition's balloon: tied to a mob or to a knot on a fence, it rises with its minecraft:balloon
// lift_force; it lifts a mob of mass 1 or less away, and pops on a hit or against a block above
class BalloonActor : public ServerActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:balloon";
    // the item and the entity share their name
    static constexpr const char *ITEM = "minecraft:balloon";
    static constexpr float SIZE = 0.4f;

    BalloonActor(uint64_t runtimeId, const std::string &identifier);

    ActorSize getSize() const override {
        return ActorSize{SIZE, SIZE};
    }

    bool hasGravity() const override {
        return false;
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

    void tick(ServerNetworkHandler &owner) override;

    // a hit of any kind pops it
    bool senseDamage(ServerNetworkHandler &owner, float &amount, const ActorDamageSource &source) override;

    // untied from its fence, it floats away
    bool onInteract(ServerNetworkHandler &owner, ServerPlayer &player) override;

    void fillSpawnMetadata(EntityDataMap &metadata) const override;

    Tag saveNbt() const override;

    void loadNbt(const Tag &data) override;

    // ties a new balloon to the mob; false when the mob takes none or already has one
    static bool tieTo(ServerNetworkHandler &owner, MobActor &mob, const ItemStack &balloon);

    // ties a new balloon to a knot on the fence or wall
    static bool tieToFence(ServerNetworkHandler &owner, Level &level, const Vector3i &fence, const ItemStack &balloon);

    // the balloon tied to the actor, null for none
    static BalloonActor *tiedTo(ServerNetworkHandler &owner, int64_t anchorId);

    void pop(ServerNetworkHandler &owner);

    void release(ServerNetworkHandler &owner);

    int64_t getAnchorId() const {
        return mAnchorId;
    }

private:
    void _anchorTo(ServerNetworkHandler &owner, int64_t anchorId, bool knot);

    void _syncAnchor(ServerNetworkHandler &owner);

    void _removeKnot(ServerNetworkHandler &owner);

    // the anchor's mass from its minecraft:balloonable; a heavy one stays on the ground
    static float _massOf(const MobActor &mob);

    int64_t mAnchorId = 0;
    // the anchor is the knot this balloon put on a fence
    bool mAnchorIsKnot = false;
    // a heavy anchor falling this far lets the balloon go
    float mFallStartY = 0.0f;
    // the item's dye color, as the client draws it
    int8_t mColor = 0;
    bool mExpired = false;
};
