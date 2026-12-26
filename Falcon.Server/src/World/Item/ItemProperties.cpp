#include "World/Item/ItemProperties.h"

#include "Scripting/Content/CustomContentRegistry.h"
#include "World/Item/BodyArmor.h"
#include "World/Item/Components/ItemComponentTypes.h"
#include "World/Item/ItemData.h"
#include "World/Item/ItemTypes.h"
#include "World/Item/VanillaItems.h"

#include <algorithm>

namespace {
    // netherite is the only armor tier that carries one, body armor included
    const float NETHERITE_KNOCKBACK_RESISTANCE = 0.1f;

    void setByte(Tag &tag, const char *key, int8_t value) {
        if (value == 0) {
            if (tag.isCompound())
                tag.remove(key);
            return;
        }
        if (!tag.isCompound())
            tag = Tag::ofCompound();
        tag.putByte(key, value);
    }
}

bool ItemProperties::canDestroy(const ItemStack &item, const std::string &blockName) {
    return std::find(item.mCanBreak.begin(), item.mCanBreak.end(), blockName) != item.mCanBreak.end();
}

bool ItemProperties::canPlaceOn(const ItemStack &item, const std::string &blockName) {
    return std::find(item.mCanPlace.begin(), item.mCanPlace.end(), blockName) != item.mCanPlace.end();
}

bool ItemProperties::isUnbreakable(const ItemStack &item) {
    return item.mTag.isCompound() && item.mTag.getByte("Unbreakable") != 0;
}

ItemLockMode ItemProperties::getLockMode(const ItemStack &item) {
    if (!item.mTag.isCompound())
        return ItemLockMode::None;

    // the game treats any non-zero value other than 1 as locked to the inventory
    const int8_t mode = item.mTag.getByte("minecraft:item_lock");
    if (mode == 0)
        return ItemLockMode::None;
    return mode == 1 ? ItemLockMode::LockInSlot : ItemLockMode::LockInInventory;
}

bool ItemProperties::keepsOnDeath(const ItemStack &item) {
    return item.mTag.isCompound() && item.mTag.getByte("minecraft:keep_on_death") != 0;
}

bool ItemProperties::allowsOffhand(const ItemStack &item) {
    if (item.isAir() || item.mDefinition == nullptr)
        return true;

    const std::string &identifier = item.mDefinition->getIdentifier();
    if (const CustomItemDefinition *custom = CustomContentRegistry::getInstance().findItem(identifier))
        return custom->mAllowOffHand;

    if (ItemDataTable::find(identifier) == nullptr)
        return true;

    const Item *type = VanillaItems::fromIdentifier(identifier);
    return (type != nullptr && type->allowsOffHand())
           || ItemDataTable::getComponents(identifier).get<AllowOffHandItemComponent>() != nullptr;
}

void ItemProperties::setUnbreakable(Tag &tag, bool unbreakable) {
    setByte(tag, "Unbreakable", unbreakable ? 1 : 0);
}

void ItemProperties::setLockMode(Tag &tag, ItemLockMode mode) {
    setByte(tag, "minecraft:item_lock", (int8_t) mode);
}

void ItemProperties::setKeepOnDeath(Tag &tag, bool keep) {
    setByte(tag, "minecraft:keep_on_death", keep ? 1 : 0);
}

float ItemProperties::getArmorKnockbackResistance(const std::string &identifier) {
    if (const BodyArmorData *body = BodyArmor::find(identifier))
        return body->mKnockbackResistance;

    const ItemData *data = ItemDataTable::find(identifier);
    if (data == nullptr || data->mArmorSlot == ArmorSlot::None)
        return 0.0f;

    return (ArmorTier) data->mArmorTier == ArmorTier::Netherite ? NETHERITE_KNOCKBACK_RESISTANCE : 0.0f;
}

float ItemProperties::getArmorKnockbackResistance(const ItemStack &item) {
    if (item.isAir() || item.mDefinition == nullptr)
        return 0.0f;

    return getArmorKnockbackResistance(item.mDefinition->getIdentifier());
}
