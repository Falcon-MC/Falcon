#pragma once

#include "World/Actor/Actor.h"
#include "Core/NBT/Tag.h"
#include "Protocol/PacketCodecContext.h"
#include "Protocol/Types/ItemStack.h"

class ItemActor : public Actor {
public:
    static const int DEFAULT_PICKUP_DELAY = 10;
    static const int LIFETIME_TICKS = 6000;
    static const int MAX_HEALTH = 5;
    static constexpr const char *IDENTIFIER = "minecraft:item";

    ItemActor(uint64_t runtimeId, const ItemStack &item);

    const char *getIdentifier() const override {
        return IDENTIFIER;
    }

    bool collidesAtSnowLayerLook() const override {
        return true;
    }

    const ItemStack &getItem() const {
        return mItem;
    }

    ItemStack &getItem() {
        return mItem;
    }

    void setItem(const ItemStack &item) {
        mItem = item;
    }

    int getPickupDelay() const {
        return mPickupDelay;
    }

    void setPickupDelay(int pickupDelay) {
        mPickupDelay = pickupDelay;
    }

    bool canPickup() const {
        return mPickupDelay <= 0;
    }

    int getAge() const {
        return mAge;
    }

    void setAge(int age) {
        mAge = age;
    }

    bool isExpired() const {
        return mAge >= LIFETIME_TICKS;
    }

    bool isRemoved() const {
        return mRemoved;
    }

    void setRemoved(bool removed) {
        mRemoved = removed;
    }

    void tick();

    Tag saveNbt() const;

    void loadNbt(const Tag &data, const PacketCodecContext &context);

private:
    friend class ItemActorHandler;

    int64_t mLastVisibilityColumn = 0;
    uint32_t mLastVisibilityWorld = 0;
    DimensionType mLastVisibilityDimension = DimensionType::Overworld;
    bool mVisibilityIndexed = false;
    bool mLastVisibilityPopulated = false;
    ItemStack mItem;
    int mPickupDelay = DEFAULT_PICKUP_DELAY;
    int mAge = 0;
    bool mRemoved = false;
    bool mRemoving = false;
};
