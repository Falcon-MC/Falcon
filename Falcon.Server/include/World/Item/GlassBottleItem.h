#pragma once

#include "World/Item/Item.h"

#include <string>

class GlassBottleItem : public Item {
public:
    static constexpr const char *IDENTIFIER = "minecraft:glass_bottle";

    explicit GlassBottleItem(const Item &base);

    static bool matches(const std::string &identifier);

    // filling a bottle changes no block
    bool needsCanPlaceOn() const override {
        return false;
    }

    bool onUseOnBlock(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                      const Vector3i &blockPosition, int32_t face, const Vector3f &clickPosition) const override;

    // fills from a full hive in front, the honey bottle kept in the dispenser when it fits
    bool dispense(const DispenseSource &source) const override;
};
