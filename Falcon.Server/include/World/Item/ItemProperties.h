#pragma once

#include "Protocol/Types/ItemStack.h"

#include <cstdint>
#include <string>

enum class ItemLockMode : uint8_t { None = 0, LockInSlot = 1, LockInInventory = 2 };

class ItemProperties {
public:
    static bool canDestroy(const ItemStack &item, const std::string &blockName);
    static bool canPlaceOn(const ItemStack &item, const std::string &blockName);
    static bool isUnbreakable(const ItemStack &item);
    static ItemLockMode getLockMode(const ItemStack &item);
    static bool keepsOnDeath(const ItemStack &item);
    static bool allowsOffhand(const ItemStack &item);

    // the item tag: a set flag makes it a compound, a cleared one leaves no key behind
    static void setUnbreakable(Tag &tag, bool unbreakable);
    static void setLockMode(Tag &tag, ItemLockMode mode);
    static void setKeepOnDeath(Tag &tag, bool keep);

    // what a worn armor piece adds to its wearer's knockback resistance
    static float getArmorKnockbackResistance(const std::string &identifier);
    static float getArmorKnockbackResistance(const ItemStack &item);
};
