#pragma once

#include "World/Item/Item.h"

class FlintAndSteelItem : public Item {
public:
    explicit FlintAndSteelItem(const Item &base);

    bool getChangedBlock(const Vector3i &clicked, int32_t face, Vector3i &changed) const override;

    bool onUseOnBlock(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                      const Vector3i &blockPosition, int32_t face, const Vector3f &clickPosition) const override;
};
