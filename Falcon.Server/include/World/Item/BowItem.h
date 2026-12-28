#pragma once

#include "World/Item/Item.h"

class BowItem : public Item {
public:
    explicit BowItem(const Item &base);

    int32_t getUseDuration(const ItemStack &item) const override;

    bool onStartUsing(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item) const override;

    ItemReleaseResult onStopUsing(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                                  int32_t elapsedTicks) const override;
};
