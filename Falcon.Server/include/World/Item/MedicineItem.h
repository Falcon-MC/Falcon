#pragma once

#include "World/Actor/MobEffect.h"
#include "World/Item/Item.h"

// Education Edition medicine: drunk like a potion, it removes one effect instead of giving one, and only a player
// suffering that effect may drink it
class MedicineItem final : public Item {
public:
    explicit MedicineItem(const Item &base) : Item(base) {}

    static bool matches(const std::string &identifier);

    // the effect the data value cures: eye drops, elixir, antidote, tonic; false for another data value
    static bool curedEffect(int32_t data, MobEffectId &effect);

    bool isConsumable() const override {
        return true;
    }

    bool canConsume(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item) const override;

    std::string getUsingConvertsTo() const override {
        return "minecraft:glass_bottle";
    }

    void onConsumed(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item) const override;
};
