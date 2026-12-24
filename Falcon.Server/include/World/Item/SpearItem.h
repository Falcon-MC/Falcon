#pragma once

#include "World/Item/Item.h"

#include <cstdint>
#include <string>
#include <vector>

class Actor;
class ServerActor;

class SpearItem : public Item {
public:
    // along the look from the eye, in blocks; what stands closer than the minimum is not hit
    struct Reach {
        float mMin = 2.0f;
        float mMax = 4.5f;
        float mCreativeMin = 2.0f;
        float mCreativeMax = 7.5f;
        // added around the box of each entity
        float mMargin = 0.25f;
    };

    // the held use button: hurts only after its delay, for a limited time, an entity the holder closes in on fast
    // enough, in blocks a second
    struct Charge {
        Reach mReach;
        int32_t mDelayTicks = 0;
        int32_t mDamageTicks = 0;
        float mMinRelativeSpeed = 4.6f;
        float mDamageMultiplier = 1.0f;
        float mDamageModifier = 0.0f;
    };

    explicit SpearItem(const Item &base);

    bool onUseAsAttack(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item) const override;

    bool onStartUsing(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item) const override;

    void onUsingTick(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                     int32_t elapsedTicks) const override;

    bool onStopUsing(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                     int32_t elapsedTicks) const override;

    // the game jabs instead of breaking the block, even in creative where the item data allows it
    bool canBreakBlocks(const ItemStack &item) const override {
        (void) item;
        return false;
    }

    static bool matches(const std::string &identifier);

    // a mob's charge, by its speed in blocks a tick
    float getKineticDamage(float speed) const;

    const std::string &getTierName() const {
        return mTierName;
    }

private:
    float getChargeDamage(float speed) const;

    float getJabDamage(const ItemStack &item) const;

    bool getLungeImpulse(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                         Vector3f &impulse) const;

    void applyLunge(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item) const;

    // every entity the look goes through within the reach, the nearest first; a block hides those behind it
    std::vector<uint64_t> findTargets(ServerNetworkHandler &owner, ServerPlayer &player, const Reach &reach) const;

    Actor *resolveTarget(ServerNetworkHandler &owner, uint64_t runtimeId) const;

    // how fast the holder closes in on the target along its look, in blocks a second
    float closingSpeedOf(ServerNetworkHandler &owner, const ServerPlayer &player, const Actor &target) const;

    bool applySpearDamage(ServerNetworkHandler &owner, ServerPlayer &attacker, Actor &target, float damage) const;

    std::string mTierName;
    Reach mJabReach;
    Charge mCharge;
};
