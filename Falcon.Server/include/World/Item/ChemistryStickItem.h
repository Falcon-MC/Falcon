#pragma once

#include "World/Item/Item.h"

class ServerPlayer;

// Education Edition's glow stick and sparkler: used once, they light (data value + 32) and burn their durability
// away; a lit sparkler dies in water
class ChemistryStickItem final : public Item {
public:
    // the data value of a lit stick: its color + LIT
    static constexpr int32_t LIT = 32;
    // a sparkler burns its 100 durability in 60 seconds: one every 12 ticks
    static constexpr int32_t BURN_INTERVAL_TICKS = 12;

    explicit ChemistryStickItem(const Item &base) : Item(base) {}

    static bool matches(const std::string &identifier);

    bool keepsDurabilityInTag() const override {
        return true;
    }

    bool allowsOffHand() const override {
        return isSparkler();
    }

    bool onUse(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item) const override;

    static bool isLit(const ItemStack &item);

    // a tick of the lit sticks a player carries: they burn, and a sparkler in water goes out for good
    static void tickPlayer(ServerNetworkHandler &owner, ServerPlayer &player, bool inWater);

private:
    bool isSparkler() const;

    // false: burnt out and gone
    static bool _burn(ItemStack &item, int32_t maxDurability);
};
