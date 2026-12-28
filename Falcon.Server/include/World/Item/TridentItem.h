#pragma once

#include "World/Item/Item.h"

class TridentItem : public Item {
public:
    explicit TridentItem(const Item &base);

    bool onStartUsing(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item) const override;

    ItemReleaseResult onStopUsing(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                                  int32_t elapsedTicks) const override;

    bool canDestroyInCreative() const override {
        return false;
    }

private:
    bool applyRiptide(ServerNetworkHandler &owner, ServerPlayer &player, int32_t level) const;
};
