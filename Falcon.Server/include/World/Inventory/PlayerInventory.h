#pragma once

#include <array>

#include "World/Inventory/Container.h"
#include "Protocol/Types/ContainerSlotType.h"

#include <cstdint>
#include <utility>
#include <vector>

class PlayerInventory : public Container {
public:
    static const int HOTBAR_SIZE = 9;
    static const int CONTAINER_SIZE = 36;
    static const int ARMOR_SIZE = 4;
    static const int CRAFTING_SIZE = 4;
    static const int CRAFTING_TABLE_SIZE = 9;
    static const int FURNACE_SIZE = 3;
    static const int ANVIL_SIZE = 2;
    static const int ANVIL_INPUT = 0;
    static const int ANVIL_MATERIAL = 1;
    static const int CARTOGRAPHY_SIZE = 2;
    static const int CARTOGRAPHY_INPUT = 0;
    static const int CARTOGRAPHY_ADDITIONAL = 1;
    static const int TRADE_SIZE = 2;
    static const int SMITHING_SIZE = 3;
    static constexpr int GRINDSTONE_SIZE = 2;
    static constexpr int GRINDSTONE_FIRST_SLOT = 16;
    // banner, dye and banner pattern, in that order
    static constexpr int LOOM_SIZE = 3;
    static constexpr int LOOM_FIRST_SLOT = 9;
    static const int STONECUTTER_INPUT_NETWORK_SLOT = 3;
    // the chemistry tables' slots in the ui container: the material reducer takes one input and fills nine
    // outputs, the compound creator takes nine inputs
    static const int MATERIAL_REDUCER_INPUT_SLOT = 8;
    static constexpr int COMPOUND_CREATOR_SIZE = 9;
    static const int COMPOUND_CREATOR_FIRST_SLOT = 18;
    static constexpr int MATERIAL_REDUCER_OUTPUT_SIZE = 9;
    static const int MATERIAL_REDUCER_OUTPUT_FIRST_SLOT = 41;
    static const int BEACON_PAYMENT_NETWORK_SLOT = 27;
    static const int SAVED_SIZE = CONTAINER_SIZE + ARMOR_SIZE;
    // the body armor is saved right behind the four worn pieces
    static const int SAVED_BODY_SLOT = SAVED_SIZE;

    static const int CONTAINER_ID_INVENTORY = 0;
    static const int CONTAINER_ID_OFFHAND = 119;
    static const int CONTAINER_ID_ARMOR = 120;
    static const int CONTAINER_ID_UI = 124;

    static const int OFFHAND_NETWORK_SLOT = 1;
    static const int CRAFTING_NETWORK_SLOT_FIRST = 28;
    static const int CRAFTING_TABLE_NETWORK_SLOT_FIRST = 32;
    static const int SMITHING_FIRST_SLOT = 51;

    static const int ARMOR_HEAD = 0;
    static const int ARMOR_TORSO = 1;
    static const int ARMOR_LEGS = 2;
    static const int ARMOR_FEET = 3;

    struct ItemChange {
        ContainerSlotType mContainer;
        int mSlot;
        ItemStack mBefore;
        ItemStack mAfter;
    };

    PlayerInventory();

    void trackItemChanges(bool inventory, bool cursor);
    bool tracksInventoryChanges() const { return mItemChanges.mInventory; }
    bool tracksCursorChanges() const { return mItemChanges.mCursor; }
    std::vector<ItemChange> takeItemChanges();
    void recordInventorySlotChange(int slot, const ItemStack &before);
    void commitItemChanges(PlayerInventory &&next);

    bool matchesSnapshot(const PlayerInventory &snapshot) const;

    static const ItemStack &getEmptyItem();

    const std::vector<ItemStack> &getContents() const {
        return mItems;
    }

    const std::vector<ItemStack> &getArmorContents() const {
        return mArmor;
    }

    const std::vector<ItemStack> &getCraftingContents() const {
        return mCrafting;
    }

    const ItemStack &getItem(int slot) const;

    void setItem(int slot, ItemStack item);

    int getContainerSize() const override {
        return CONTAINER_SIZE;
    }

    const ItemStack &getContainerItem(int slot) const override {
        return getItem(slot);
    }

    void _setContainerItem(int slot, ItemStack item) override {
        setItem(slot, std::move(item));
    }

    const ItemStack &getArmor(int slot) const;

    void setArmor(int slot, ItemStack item);

    const ItemStack &getCraftingItem(int slot) const;

    void setCraftingItem(int slot, ItemStack item);

    const std::vector<ItemStack> &getCraftingTableContents() const {
        return mCraftingTable;
    }

    const ItemStack &getCraftingTableItem(int slot) const;

    void setCraftingTableItem(int slot, ItemStack item);

    const std::vector<ItemStack> &getFurnaceContents() const {
        return mFurnace;
    }

    const ItemStack &getFurnaceItem(int slot) const;

    void setFurnaceItem(int slot, ItemStack item);

    const ItemStack &getAnvilItem(int slot) const;

    void setAnvilItem(int slot, ItemStack item);

    const ItemStack &getCartographyItem(int slot) const;

    void setCartographyItem(int slot, ItemStack item);

    // the two wanted items of the trade screen
    const ItemStack &getTradeItem(int slot) const;

    void setTradeItem(int slot, ItemStack item);

    const ItemStack &getStonecutterInput() const {
        return mStonecutterInput;
    }

    void setStonecutterInput(ItemStack item);

    const ItemStack &getBeaconPayment() const {
        return mBeaconPayment;
    }

    void setBeaconPayment(ItemStack item);

    static int grindstoneIndex(ContainerSlotType container);

    const ItemStack &getGrindstoneItem(int index) const {
        return mGrindstone[(size_t) index];
    }
    void setGrindstoneItem(int index, ItemStack item);

    static int loomIndex(ContainerSlotType container);

    const ItemStack &getLoomItem(int index) const {
        return mLoom[(size_t) index];
    }
    void setLoomItem(int index, ItemStack item);

    static int smithingIndex(ContainerSlotType container);

    const ItemStack &getCompoundCreatorItem(int index) const {
        return mCompoundCreator[(size_t) index];
    }
    void setCompoundCreatorItem(int index, ItemStack item);

    const ItemStack &getMaterialReducerInput() const {
        return mMaterialReducerInput;
    }
    void setMaterialReducerInput(ItemStack item);

    const ItemStack &getMaterialReducerOutput(int index) const {
        return mMaterialReducerOutput[(size_t) index];
    }
    void setMaterialReducerOutput(int index, ItemStack item);

    // every item in a chemistry table's slots, now out of them: the tables keep nothing once closed
    std::vector<ItemStack> takeChemistryItems();

    const ItemStack &getSmithingItem(int index) const {
        return mSmithing[(size_t) index];
    }
    void setSmithingItem(int index, ItemStack item);

    const ItemStack &getOffhand() const {
        return mOffhand;
    }

    void setOffhand(ItemStack item);

    // no screen shows it: commands and scripts fill it, as on any mob
    const ItemStack &getBodyArmor() const {
        return mBodyArmor;
    }

    void setBodyArmor(ItemStack item);

    const ItemStack &getCursor() const {
        return mCursor;
    }

    void setCursor(ItemStack item);

    int getSelectedSlot() const {
        return mSelectedSlot;
    }

    void setSelectedSlot(int slot);

    // the hand an item use names: the held item reads and writes the offhand while it is active
    const ItemStack &getItemInHand() const {
        return mOffhandActive ? mOffhand : getItem(mSelectedSlot);
    }

    void setItemInHand(ItemStack item) {
        if (mOffhandActive)
            setOffhand(std::move(item));
        else
            setItem(mSelectedSlot, std::move(item));
    }

    bool isOffhandActive() const {
        return mOffhandActive;
    }

    void setOffhandActive(bool active) {
        mOffhandActive = active;
    }

    void swapOffhand();

    ItemStack *resolveSlot(ContainerSlotType container, int slot);

    const ItemStack *resolveSlot(ContainerSlotType container, int slot) const;

    int getFirstEmptySlot() const;

    // armor, loom, beacon and enchanting slots take only their kind of item
    bool canHoldInSlotType(ContainerSlotType container, int slot, const ItemStack &item) const override;

    bool addItem(const ItemStack &item);

    bool addItem(const ItemStack &item, std::vector<int> &outTouchedSlots);

    int addItemPartial(const ItemStack &item, std::vector<int> &outTouchedSlots);

    void clear();

    void assignNetId(ItemStack &item);

    static bool canStack(const ItemStack &left, const ItemStack &right);

    static int getMaxStackSize(const ItemStack &item);

private:
    // request and save copies have their own contents; the journal belongs to the live inventory
    struct ItemChanges {
        ItemChanges() = default;
        ItemChanges(const ItemChanges &) {}
        ItemChanges &operator=(const ItemChanges &) { return *this; }

        bool mInventory = false;
        bool mCursor = false;
        std::vector<ItemChange> mPending;
    };

    void _recordItemChange(ContainerSlotType container, int slot, const ItemStack &before, const ItemStack &after);
    ItemChanges mItemChanges;
    std::vector<ItemStack> mItems;
    std::vector<ItemStack> mArmor;
    std::vector<ItemStack> mCrafting;
    std::vector<ItemStack> mCraftingTable;
    std::vector<ItemStack> mFurnace;
    std::vector<ItemStack> mSmithing;
    std::array<ItemStack, GRINDSTONE_SIZE> mGrindstone{ItemStack::air(), ItemStack::air()};
    std::array<ItemStack, LOOM_SIZE> mLoom{ItemStack::air(), ItemStack::air(), ItemStack::air()};
    std::array<ItemStack, COMPOUND_CREATOR_SIZE> mCompoundCreator;
    ItemStack mMaterialReducerInput;
    std::array<ItemStack, MATERIAL_REDUCER_OUTPUT_SIZE> mMaterialReducerOutput;
    std::vector<ItemStack> mAnvil;
    std::vector<ItemStack> mCartography;
    std::vector<ItemStack> mTrade;
    ItemStack mOffhand;
    ItemStack mBodyArmor;
    ItemStack mCursor;
    ItemStack mEnchantingInput;
    ItemStack mEnchantingMaterial;
    ItemStack mStonecutterInput;
    ItemStack mBeaconPayment;
    int mSelectedSlot;
    int32_t mNextNetId;
    bool mOffhandActive = false;
};
