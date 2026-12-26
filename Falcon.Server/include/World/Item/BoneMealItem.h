#pragma once

#include "World/Item/Item.h"

// bone meal, and Education Edition's super fertilizer: the same uses, a crop matures and a sapling grows its tree
// in one go
class BoneMealItem : public Item {
public:
    explicit BoneMealItem(const Item &base);

    static bool matches(const std::string &identifier);

    bool getChangedBlock(const Vector3i &clicked, int32_t face, Vector3i &changed) const override;

    bool onUseOnBlock(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                      const Vector3i &blockPosition, int32_t face, const Vector3f &clickPosition) const override;

    bool dispense(const DispenseSource &source) const override;

    bool fertilizeBlock(ServerNetworkHandler &owner, Level &level, const Vector3i &position) const override;

    bool isFertilizer() const override {
        return true;
    }

private:
    static constexpr int USE_COOLDOWN_TICKS = 4;
    // more than any crop's age: the super fertilizer grows it to the end
    static constexpr int RAPID_CROP_GROWTH = 16;

    bool isRapid() const;

    // false: the block takes no bone meal
    static bool fertilize(ServerNetworkHandler &owner, Level &level, const Vector3i &position, bool rapid,
                          ServerPlayer *player = nullptr);

    static bool applyToGrass(ServerNetworkHandler &owner, Level &level, const Vector3i &position, ServerPlayer *player);

    static bool applyToNylium(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                              const BlockState &state, ServerPlayer *player);

    static bool applyToNetherrack(Level &level, const Vector3i &position, ServerPlayer *player);
};
