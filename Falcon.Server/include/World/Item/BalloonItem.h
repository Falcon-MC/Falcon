#pragma once

#include "World/Item/Item.h"

// Education Edition's balloon: used on a fence or a wall it ties a balloon there; a mob takes one through its own
// interaction, as a lead
class BalloonItem final : public Item {
public:
    explicit BalloonItem(const Item &base) : Item(base) {}

    static bool matches(const std::string &identifier);

    bool onUseOnBlock(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                      const Vector3i &blockPosition, int32_t face, const Vector3f &clickPosition) const override;
};
