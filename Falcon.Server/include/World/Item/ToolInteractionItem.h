#pragma once

#include "World/Item/Item.h"

class ToolInteractionItem final : public Item {
public:
    explicit ToolInteractionItem(const Item &base);

    static bool matches(const std::string &identifier);

    bool getChangedBlock(const Vector3i &clicked, int32_t face, Vector3i &changed) const override;

    bool onUseOnBlock(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                      const Vector3i &blockPosition, int32_t face, const Vector3f &clickPosition) const override;

    bool takesPriorityOverBlockInteraction() const override {
        return true;
    }
};
