#pragma once

#include "World/Level/Block/Actor/BlockActor.h"
#include "World/Level/Block/Inventory/SimpleContainerInventory.h"

#include <memory>
#include <string>
#include <vector>

class ContainerBlockActor : public BlockActor {
public:
    explicit ContainerBlockActor(int size) : mInventory(size) {}

    Tag saveNbt() const override;

    void loadNbt(const Tag &data, const PacketCodecContext &context) override;

    Container *getContainer() override {
        return &mInventory;
    }

    SimpleContainerInventory &getInventory() {
        return mInventory;
    }

    const SimpleContainerInventory &getInventory() const {
        return mInventory;
    }

    void addViewer() {
        ++mViewers;
    }

    void removeViewer() {
        if (mViewers > 0)
            --mViewers;
    }

    int getViewerCount() const {
        return mViewers;
    }

protected:
    SimpleContainerInventory mInventory;

private:
    int mViewers = 0;
};

class BarrelBlockActor final : public ContainerBlockActor {
public:
    static constexpr const char *BLOCK_ACTOR_ID = "Barrel";

    static const int SIZE = 27;

    BarrelBlockActor() : ContainerBlockActor(SIZE) {}

    const char *getBlockActorId() const override {
        return BLOCK_ACTOR_ID;
    }
};

class ShulkerBoxBlockActor final : public ContainerBlockActor {
public:
    static constexpr const char *BLOCK_ACTOR_ID = "ShulkerBox";

    static const int SIZE = 27;

    ShulkerBoxBlockActor() : ContainerBlockActor(SIZE) {
        mInventory.setRejectsShulkerBoxes(true);
    }

    const char *getBlockActorId() const override {
        return BLOCK_ACTOR_ID;
    }

    Tag saveNbt() const override;

    void loadNbt(const Tag &data, const PacketCodecContext &context) override;

    Tag getSpawnCompound() const override;

    void setFacing(int8_t facing) {
        mFacing = facing;
    }

    int8_t getFacing() const {
        return mFacing;
    }

private:
    int8_t mFacing = 1;
};

class DispenserBlockActor final : public ContainerBlockActor {
public:
    static constexpr const char *BLOCK_ACTOR_ID = "Dispenser";

    static const int SIZE = 9;

    DispenserBlockActor() : ContainerBlockActor(SIZE) {}

    const char *getBlockActorId() const override {
        return BLOCK_ACTOR_ID;
    }
};

class DropperBlockActor final : public ContainerBlockActor {
public:
    static constexpr const char *BLOCK_ACTOR_ID = "Dropper";

    static const int SIZE = 9;

    DropperBlockActor() : ContainerBlockActor(SIZE) {}

    const char *getBlockActorId() const override {
        return BLOCK_ACTOR_ID;
    }
};

class BrewingStandBlockActor final : public ContainerBlockActor {
public:
    static constexpr const char *BLOCK_ACTOR_ID = "BrewingStand";

    static const int SIZE = 5;

    static const int SLOT_INGREDIENT = 0;
    static const int SLOT_FUEL = 4;
    static const int FIRST_POTION_SLOT = 1;
    static const int POTION_SLOTS = 3;
    static constexpr int MAX_BREW_TIME = 400;
    static const int FUEL_PER_BLAZE_POWDER = 20;

    BrewingStandBlockActor() : ContainerBlockActor(SIZE) {}

    static bool acceptsHopperItem(int slot, const ItemStack &item, const ItemStack &existing);

    const char *getBlockActorId() const override {
        return BLOCK_ACTOR_ID;
    }

    Tag saveNbt() const override;

    void loadNbt(const Tag &data, const PacketCodecContext &context) override;

    Tag getSpawnCompound() const override;

    bool tick(ServerNetworkHandler &owner) override;

private:
    bool _hasMix() const;

    void _restockFuel(ServerNetworkHandler &owner);

    void _brew(ServerNetworkHandler &owner);

    void _stopBrewing(ServerNetworkHandler &owner);

    void _sendProperty(ServerNetworkHandler &owner, int property, int value) const;

    void _updateSlotStates(ServerNetworkHandler &owner);

    int mBrewTime = 0;
    int mFuelAmount = 0;
    int mFuelTotal = 0;
    std::shared_ptr<ItemDefinition> mBrewingIngredient;
};

class CrafterBlockActor final : public ContainerBlockActor {
public:
    static constexpr const char *BLOCK_ACTOR_ID = "Crafter";

    static const int SIZE = 9;

    // how long the crafting state stays on after a craft
    static const int CRAFTING_TICKS = 6;

    CrafterBlockActor() : ContainerBlockActor(SIZE) {}

    const char *getBlockActorId() const override {
        return BLOCK_ACTOR_ID;
    }

    // the items and the disabled slots; the crafting ticks only travel to clients
    Tag saveNbt() const override;

    void loadNbt(const Tag &data, const PacketCodecContext &context) override;

    Tag getSpawnCompound() const override;

    // the crafting state goes off when the ticks run out
    bool tick(ServerNetworkHandler &owner) override;

    // only an empty slot can be disabled; false when nothing changed
    bool setSlotDisabled(int slot, bool disabled);

    // disabled slots plus filled slots
    int getComparatorSignal() const;

    int mCraftingTicks = 0;
};

class CampfireBlockActor final : public ContainerBlockActor {
public:
    static constexpr const char *BLOCK_ACTOR_ID = "Campfire";

    static const int SIZE = 4;
    static constexpr int COOK_TIME = 600;

    CampfireBlockActor() : ContainerBlockActor(SIZE) {}

    const char *getBlockActorId() const override {
        return BLOCK_ACTOR_ID;
    }

    Container *getContainer() override {
        return nullptr;
    }

    Tag saveNbt() const override;

    void loadNbt(const Tag &data, const PacketCodecContext &context) override;

    Tag getSpawnCompound() const override;

    bool tick(ServerNetworkHandler &owner) override;

    bool addFood(const ItemStack &item);

private:
    bool _isSoul() const;

    int mCookTimes[SIZE] = {};
};

class ShelfBlockActor final : public ContainerBlockActor {
public:
    static constexpr const char *BLOCK_ACTOR_ID = "Shelf";

    static const int SIZE = 3;

    ShelfBlockActor() : ContainerBlockActor(SIZE) {}

    const char *getBlockActorId() const override {
        return BLOCK_ACTOR_ID;
    }

    // the client draws the items: they travel with the block actor
    Tag getSpawnCompound() const override;
};

class ChiseledBookshelfBlockActor final : public ContainerBlockActor {
public:
    static constexpr const char *BLOCK_ACTOR_ID = "ChiseledBookshelf";

    static const int SIZE = 6;

    ChiseledBookshelfBlockActor() : ContainerBlockActor(SIZE) {}

    const char *getBlockActorId() const override {
        return BLOCK_ACTOR_ID;
    }

    // Items holds all six slots by position, empty ones too, as the game saves them
    Tag saveNbt() const override;

    void loadNbt(const Tag &data, const PacketCodecContext &context) override;

    Tag getSpawnCompound() const override;

    // an item of the minecraft:bookshelf_books tag: the only items a slot takes
    static bool isBook(const ItemStack &item);

    // one book in an empty slot; the slot becomes the last one used
    bool insertBook(int slot, const ItemStack &book);

    // the book in the slot, air without one; the slot becomes the last one used
    ItemStack takeBook(int slot);

    // books_stored: bit n set while slot n holds a book
    int getBooksStored() const;

    // 1 to 6 for the slot last filled or emptied, 0 before any; read by comparators
    int getLastInteractedSlot() const {
        return mLastInteractedSlot;
    }

private:
    int mLastInteractedSlot = 0;
};

class DecoratedPotBlockActor final : public ContainerBlockActor {
public:
    static constexpr const char *BLOCK_ACTOR_ID = "DecoratedPot";

    static const int SIZE = 1;

    DecoratedPotBlockActor() : ContainerBlockActor(SIZE) {}

    const char *getBlockActorId() const override {
        return BLOCK_ACTOR_ID;
    }

    // how the pot moves on the client when an item goes in or is refused
    enum class Wobble : int8_t { None = 0, Refused = 1, Inserted = 2 };

    // the item under "item", as the game saves it; Falcon used to write the list of a container
    Tag saveNbt() const override;

    Tag getSpawnCompound() const override;

    void loadNbt(const Tag &data, const PacketCodecContext &context) override;

    // the four sherd or brick item names, kept as the game saves them
    const Tag *getSherds() const {
        return mSherds.isList() ? &mSherds : nullptr;
    }

    void setSherds(const Tag &sherds) {
        mSherds = sherds;
    }

    // the four items the pot falls into: its sherds, a brick for each plain face
    std::vector<std::string> getShards() const;

    // one item of the stack, into an empty pot or on top of the same items; false when the pot refuses it
    bool insertOne(const ItemStack &held);

    const ItemStack &getItem() const {
        return mInventory.getContainerItem(0);
    }

    // sent with the next spawn data; back to None afterwards, or a player who comes later sees the pot move
    void setWobble(Wobble wobble) {
        mWobble = wobble;
    }

private:
    Tag mSherds;
    Wobble mWobble = Wobble::None;
};

class LecternBlockActor final : public ContainerBlockActor {
public:
    static constexpr const char *BLOCK_ACTOR_ID = "Lectern";

    static const int SIZE = 1;

    LecternBlockActor() : ContainerBlockActor(SIZE) {}

    const char *getBlockActorId() const override {
        return BLOCK_ACTOR_ID;
    }

    Tag saveNbt() const override;

    void loadNbt(const Tag &data, const PacketCodecContext &context) override;

    bool hasBook() const {
        return !mInventory.getContainerItem(0).isAir();
    }

    const ItemStack &getBook() const {
        return mInventory.getContainerItem(0);
    }

    // one book in slot 0, back to its first page
    void setBook(ItemStack book);

    // the book, now out of the lectern; air when there was none
    ItemStack takeBook();

    int mPage = 0;
    int mTotalPages = 0;
};

class EnchantTableBlockActor final : public ContainerBlockActor {
public:
    static constexpr const char *BLOCK_ACTOR_ID = "EnchantTable";

    static const int SIZE = 2;

    EnchantTableBlockActor() : ContainerBlockActor(SIZE) {}

    const char *getBlockActorId() const override {
        return BLOCK_ACTOR_ID;
    }
};

// the lab table's: what it holds for the next reaction
class ChemistryTableBlockActor final : public ContainerBlockActor {
public:
    static constexpr const char *BLOCK_ACTOR_ID = "ChemistryTable";

    static const int SIZE = 9;

    ChemistryTableBlockActor() : ContainerBlockActor(SIZE) {}

    const char *getBlockActorId() const override {
        return BLOCK_ACTOR_ID;
    }
};
