#pragma once

#include "World/Inventory/Container.h"
#include "Protocol/PacketCodecContext.h"

#include <cstdint>
#include <vector>

class PlayerInventory;

class BundleInventory : public Container {
public:
    static constexpr int SIZE = 64;
    // what a full stack weighs, whatever its size
    static constexpr int STACK_WEIGHT = 64;

    static const char *TAG_BUNDLE_ID;
    static const char *TAG_STORAGE_CONTENT;

    static bool isBundle(const ItemStack &item);

    // shulker boxes are the bundle's banned items; bundles themselves nest
    static bool accepts(const ItemStack &item);

    static int32_t nextBundleId();

    static int32_t getBundleId(const ItemStack &bundle);

    static bool ensureBundleId(ItemStack &bundle);

    static std::vector<ItemStack> readContents(const ItemStack &bundle, const PacketCodecContext &context);

    static void writeContents(ItemStack &bundle, const std::vector<ItemStack> &contents);

    static int getWeight(const ItemStack &item, const PacketCodecContext &context);

    static int getTotalWeight(const std::vector<ItemStack> &contents, const PacketCodecContext &context);

    static int getWeightLimit(const ItemStack &bundle);

    static bool prepareBundleIds(PlayerInventory &inventory, std::vector<int> &outTouchedSlots);

    static bool prepareBundleIds(Container &container);

    // ids restart with the server, so an older bundle can meet a new one under the same id: every bundle a
    // request can name gets its own, or one could be written with the other's contents
    static bool separateBundleIds(PlayerInventory &inventory, Container *container);

    BundleInventory(ItemStack &bundle, const PacketCodecContext &context);

    int getContainerSize() const override;

    const ItemStack &getContainerItem(int slot) const override;

    void _setContainerItem(int slot, ItemStack item) override;

    const std::vector<ItemStack> &getContents() const {
        return mContents;
    }

    int getFirstOccupiedSlot() const;

    void save();

private:
    ItemStack &mBundle;
    const PacketCodecContext &mContext;
    std::vector<ItemStack> mContents;
};
