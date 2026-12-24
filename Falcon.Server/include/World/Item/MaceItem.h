#pragma once

#include "World/Item/Item.h"

#include <cstdint>

class MaceItem : public Item {
public:
    // smash bonus fall cap: above any real world-height fall, only bounds a client-controlled value
    static const int32_t MAX_SMASH_FALL = 1024;

    explicit MaceItem(const Item &base);

    float getAttackDamageBonus(const ItemStack &item, ServerPlayer &attacker) const override;

    const char *getAttackCause(const ServerPlayer &attacker) const override;

    float getArmorEfficiency(const ItemStack &item) const override;

    void onPostAttack(ServerNetworkHandler &owner, ServerPlayer &attacker, Actor &victim, float damage,
                      const ItemStack &item) const override;

    bool canDestroyInCreative() const override {
        return false;
    }

    // what the blow adds to the damage of the mace, 0 after too short a fall
    static float computeSmashDamage(float fallDistance);

private:
    static void smash(ServerNetworkHandler &owner, ServerPlayer &attacker, Actor &victim);

    static void pushNearby(ServerNetworkHandler &owner, const ServerPlayer &attacker, const Actor &victim);

    static void applyWindBurst(ServerNetworkHandler &owner, ServerPlayer &attacker, int32_t level);
};
