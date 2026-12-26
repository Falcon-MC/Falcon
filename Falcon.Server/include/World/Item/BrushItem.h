#pragma once

#include "World/Item/Item.h"

class BrushItem final : public Item {
public:
    explicit BrushItem(const Item &base);

    static bool matches(const std::string &identifier);

    bool getChangedBlock(const Vector3i &clicked, int32_t face, Vector3i &changed) const override;

    bool onUseOnBlock(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                      const Vector3i &blockPosition, int32_t face, const Vector3f &clickPosition) const override;

    // BrushItem ctor
    int32_t getUseDuration(const ItemStack &item) const override {
        (void) item;
        return 72000;
    }
};
